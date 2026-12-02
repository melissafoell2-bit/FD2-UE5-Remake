#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosStory.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2SourceHeapVm.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalBeamHeapTest,"Fd2.Dos.OriginalBeamHeap",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalBeamHeapTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/beam-heap40");
    const auto Load=[&](const FString& Name,TArray<uint8>& Bytes)
    {if(FFileHelper::LoadFileToArray(Bytes,*(Root/Name)))return true;AddError(TEXT("Missing original beam input/result: ")+Name);return false;};
    const auto EqualFile=[&](const FString& Label,const FString& File,const std::vector<uint8>& Actual)
    {TArray<uint8> Expected;if(!Load(File,Expected))return false;
        return TestTrue(Label,Actual.size()==static_cast<size_t>(Expected.Num()) &&
            std::equal(Actual.begin(),Actual.end(),Expected.GetData()));};
    const auto Vector=[](const TArray<uint8>& Bytes)
    {return std::vector<uint8>(Bytes.GetData(),Bytes.GetData()+Bytes.Num());};
    constexpr uint32 HeapBase=0x1f6000,ControlBase=0x1ee7a8,FieldBase=0x245018,TempBase=0x305018;
    constexpr uint32 Length=153216;
    constexpr double Start=23.25;
    const auto DrawDeclared=[](FFd2IndexedCanvas& Frame,EFd2FieldEffectDrawPart Part)
    {
        if(Part==EFd2FieldEffectDrawPart::TerrainOnly)
        {
            for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)
                Frame.Pixel(X+4,Y+4,static_cast<uint8>(X*11+Y*19+(X/24)*3+31));
            // Four explicit writes outside the view in the original leaf.
            // LogicalOrigin=31076; allocation offset768 is(-212,-66).
            for(int32 X=0;X<4;++X)Frame.Pixel(-212+X,-66,std::array<uint8,4>{9,4,0x87,0xc2}[X]);
        }
        else for(int32 Y=20;Y<180;Y+=7)for(int32 X=11;X<305;X+=5)Frame.Pixel(X+4,Y+4,0xc8);
    };
    TArray<uint8> InitialHeap,InitialKnown,InitialControl,InitialVga;
    if(!Load(TEXT("input-heap.bin"),InitialHeap) || !Load(TEXT("input-known.bin"),InitialKnown) ||
       !Load(TEXT("input-control.bin"),InitialControl) || !Load(TEXT("input-vga.bin"),InitialVga))return false;
    if(!TestEqual(TEXT("Declared independent VGA input is complete"),InitialVga.Num(),64000))return false;
    for(const double Delta:{1./240.,.25})
    {
        FFd2DosStory Story;FFd2IndexedCanvas Presented;
        fd2::SourceHeapInstall Install;Install.control=ControlBase+8;
        Install.origin="Declared beam40 component after original captured3B086; no campaign/startup migration";
        Install.regions={{ControlBase,Vector(InitialControl),std::vector<uint8>(InitialControl.Num(),1)},
                         {HeapBase,Vector(InitialHeap),Vector(InitialKnown)}};
        Install.allocations.push_back({FieldBase,Length,fd2::SourceAllocationKind::Buffer,0,-1});
        const auto Installed=fd2::SourceHeapVm::Install(Story.Vm,std::move(Install));
        if(!TestTrue(TEXT("Install independent original pre-beam memory"),Installed.ok))
        {AddError(UTF8_TO_TCHAR(Installed.message.c_str()));return false;}
        const auto Role=fd2::SourceHeapVm::BindRole(Story.Vm,fd2::SourceHeapRole::FieldBacking,FieldBase);
        if(!TestTrue(TEXT("Original3A49 remains its distinct live allocation"),Role.ok))return false;
        if(!Story.Vm.MapMemory(0xa0000,Vector(InitialVga),true)){AddError(TEXT("Declared VGA input could not be mapped"));return false;}
        Story.EndingRasterActive=true; // existing raw-VGA consumer domain
        Story.SetGlobal(0x3aa9,8);Story.SetGlobal(0x3aad,6);
        Story.SetGlobal(0x3c07,2);Story.SetGlobal(0x3c0b,1);Story.SetGlobal(0x3c0f,42);
        Story.SourceExecutionSeconds=Start;Story.ActionStartedAtSourceSeconds=Start;
        Presented.BeginSourceTracking();
        for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Presented.Pixel(X,Y,InitialVga[Y*320+X]);
        int32 Terrain=0,Layers=0,Copies=0;bool Equal=true;
        const auto CheckRegion=[&](uint32 Address,uint32 Size,const FString& Stem,const FString& Kind)
        {
            fd2::SourceHeapRegion Actual;const auto Read=fd2::SourceHeapVm::Snapshot(Story.Vm,Address,Size,Actual);
            if(!Read.ok){AddError(UTF8_TO_TCHAR(Read.message.c_str()));return false;}
            return EqualFile(Stem+TEXT(" complete bytes"),Stem+TEXT("-")+Kind+TEXT(".bin"),Actual.bytes) &&
                EqualFile(Stem+TEXT(" complete known mask"),Stem+TEXT("-")+Kind+TEXT("-known.bin"),Actual.known);
        };
        Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Frame){Frame=Presented;},
            [&](FFd2IndexedCanvas& Frame,EFd2FieldEffectDrawPart Part,double Seconds,int32 Rows,bool Palette,FString&)
            {
                Equal&=TestTrue(TEXT("Every beam raster runs in its full153216-byte physical scope"),Frame.SourceSurfaceActive()&&Frame.Pixels().Num()==Length);
                Equal&=TestEqual(TEXT("Beam F636/FEF1 uses192 rows"),Rows,192);
                Equal&=TestFalse(TEXT("Beam does not invent a palette-cycle call"),Palette);
                if(Part==EFd2FieldEffectDrawPart::TerrainOnly)
                {
                    ++Terrain;
                    Equal&=TestTrue(TEXT("Temporary exists before F636"),Story.Beam.Temporary==TempBase);
                    Equal&=CheckRegion(TempBase,Length,TEXT("allocated"),TEXT("temporary"));
                    Equal&=TestEqual(TEXT("F636 occurs at source entry"),Seconds,Start);
                }
                else
                {
                    Equal&=TestTrue(TEXT("1F78E invokes only FEF1 layers"),Part==EFd2FieldEffectDrawPart::UnitsAndForeground);
                    Equal&=TestTrue(TEXT("Each FEF1 retains its actual5ms boundary"),FMath::Abs(Seconds-(Start+Layers*.005))<1.e-9);
                    ++Layers;
                }
                DrawDeclared(Frame,Part);return Equal;
            },[&](const FFd2IndexedCanvas& Frame,int32 Index)
            {
                Equal&=TestEqual(TEXT("Original frame copy order"),Index,Copies);
                Equal&=CheckRegion(FieldBase,Length,FString::Printf(TEXT("frame%d"),Index),TEXT("field"));
                Equal&=CheckRegion(TempBase,Length,TEXT("prepared"),TEXT("temporary"));
                TArray<uint8> Expected;if(!Load(FString::Printf(TEXT("frame%d-vga.bin"),Index),Expected)){Equal=false;return;}
                Equal&=TestTrue(TEXT("F5F8 full VGA preserves border and exact59904 copied bytes"),Frame.Pixels()==Expected);
                bool FoundVga=false;
                for(const auto& Region:Story.Vm.State().memory)if(Region.address==0xa0000)
                {
                    FoundVga=true;Equal&=TestTrue(TEXT("Raw text sees the same current VM VGA after every actual F5F8"),
                        Region.bytes==Vector(Expected) && std::all_of(Region.initialized.begin(),Region.initialized.end(),[](uint8 Value){return Value==1;}));
                }
                Equal&=TestTrue(TEXT("Existing VGA mapping is retained"),FoundVga);
                Presented=Frame;++Copies;
            });
        if(!Story.PrepareBeamSurface({156,88},30,8,Error)){AddError(Error);return false;}
        if(!TestEqual(TEXT("F636 prepares the temporary exactly once"),Terrain,1))return false;
        if(!CheckRegion(TempBase,Length,TEXT("prepared"),TEXT("temporary")))return false;
        Story.View.CurrentTextTokens.Add(1);Story.View.DialogVisible=true;
        // QueueBeam emits sound here, then the first frame before its first wait.
        if(!Story.PresentBeamFrame(0,Start,Error)){AddError(Error);return false;}
        if(!TestTrue(TEXT("First actual viewport copy retires the preceding text overlay"),Story.View.CurrentTextTokens.IsEmpty()&&!Story.View.DialogVisible))return false;
        FFd2DosStory::FTimedAction Action;Action.Kind=FFd2DosStory::EAction::Beam;Action.Duration=.673;
        Story.ActionElapsed=0.;Story.BeginAction(Action);
        bool SawLive=false,SawFreed=false;
        for(double Elapsed=0.;Elapsed<.673;)
        {
            Elapsed=FMath::Min(.673,Elapsed+Delta);Story.ActionElapsed=Elapsed;
            Story.SourceExecutionSeconds=Start+Elapsed;
            Story.UpdateAction(Action,Elapsed/.673);
            if(Story.View.Faulted){AddError(Story.View.Error);return false;}
            fd2::SourceHeapAllocation Allocation;
            const bool Live=fd2::SourceHeapVm::Allocation(Story.Vm,TempBase,Allocation).ok;
            if(Elapsed<.045-1.e-10){SawLive=true;Equal&=TestTrue(TEXT("Temporary remains live throughout nine5ms waits"),Live);}
            else {SawFreed=true;Equal&=TestFalse(TEXT("Temporary is already free during500ms hold and white fade"),Live);}
            const int32 BeforeLayers=Layers,BeforeCopies=Copies;
            Story.DrawSourceDialogue(Assets,Presented);Story.DrawSourceDialogue(Assets,Presented);
            Equal&=TestTrue(TEXT("Host render performs no extra F636/FEF1/copy"),Terrain==1&&Layers==BeforeLayers&&Copies==BeforeCopies);
        }
        Equal&=TestTrue(TEXT("Test observed release boundary"),SawFreed&&(Delta>.045||SawLive));
        Equal&=TestEqual(TEXT("Nine source layers and copies survive coarse host delta"),Layers,9);
        Equal&=TestEqual(TEXT("Exactly nine VGA copies"),Copies,9);
        Equal&=TestEqual(TEXT("Source free is timestamped before the500ms hold"),Story.Beam.ReleasedAtSeconds,Start+.045);
        Equal&=TestEqual(TEXT("Original white fade has32 writes"),Story.View.PaletteWriteRevision,uint64(32));
        fd2::SourceHeapRegion Heap;const fd2::VmMemoryRegion* Control=nullptr;
        const auto H=fd2::SourceHeapVm::Snapshot(Story.Vm,HeapBase,InitialHeap.Num(),Heap);
        // Snapshot is intentionally restricted to arena payload, excluding the
        // separately mapped source allocator control region. Read that exact
        //48-byte VM region for this comparison, without widening the API.
        for(const auto& Region:Story.Vm.State().memory)if(Region.address==ControlBase)Control=&Region;
        if(!H.ok || !Control || Control->bytes.size()!=48){AddError(TEXT("Released source heap/control snapshot failed"));return false;}
        Equal&=EqualFile(TEXT("Complete heap after real source free"),TEXT("freed-heap.bin"),Heap.bytes);
        Equal&=EqualFile(TEXT("Complete heap known mask after real source free"),TEXT("freed-known.bin"),Heap.known);
        Equal&=EqualFile(TEXT("Original allocator control after free"),TEXT("freed-control.bin"),Control->bytes);
        uint32 Fast=0,Slow=0;Story.ReadGlobal(0x3c07,Fast);Story.ReadGlobal(0x3c0b,Slow);
        Equal&=TestTrue(TEXT("No extra100C5 in beam F636 or FEF1"),Fast==2&&Slow==1);
        // Actual backing is the lasting9th result; the freed temporary remains
        // readable as raw arena payload, including nonzero opaque padding.
        Equal&=CheckRegion(FieldBase,Length,TEXT("frame8"),TEXT("field"));
        if(!Equal)return false;
    }
    {
        // Existing late component/old-save domain has explicit VM allocations,
        // not an admitted DOS arena. Its untouched padding must stay unknown.
        FFd2DosStory Story;FFd2IndexedCanvas Presented;int32 Copies=0;bool Equal=true;
        Story.SourceExecutionSeconds=Start;Story.ActionStartedAtSourceSeconds=Start;
        Presented.BeginSourceTracking();
        for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Presented.Pixel(X,Y,InitialVga[Y*320+X]);
        Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Frame){Frame=Presented;},
            [&](FFd2IndexedCanvas& Frame,EFd2FieldEffectDrawPart Part,double,int32,bool,FString&)
            {
                if(Part==EFd2FieldEffectDrawPart::TerrainOnly)
                    Equal&=TestTrue(TEXT("Legacy malloc has no invented known payload"),
                        std::all_of(Frame.SourceKnownMask().begin(),Frame.SourceKnownMask().end(),[](uint8 Value){return Value==0;}));
                DrawDeclared(Frame,Part);return Equal;
            },[&](const FFd2IndexedCanvas& Frame,int32 Index)
            {
                TArray<uint8> Expected;if(!Load(FString::Printf(TEXT("frame%d-vga.bin"),Index),Expected)){Equal=false;return;}
                Equal&=TestTrue(TEXT("Declared legacy field producer reaches the same visible source frame"),Frame.Pixels()==Expected);
                Presented=Frame;++Copies;
            });
        if(!Story.PrepareBeamSurface({156,88},30,8,Error)){AddError(Error);return false;}
        const uint32 Temporary=Story.Beam.Temporary;
        if(!Story.PresentBeamFrame(0,Start,Error)){AddError(Error);return false;}
        FFd2DosStory::FTimedAction Action;Action.Kind=FFd2DosStory::EAction::Beam;Action.Duration=.673;
        Story.ActionElapsed=0.;Story.BeginAction(Action);Story.ActionElapsed=.673;
        Story.UpdateAction(Action,1.);
        if(Story.View.Faulted){AddError(Story.View.Error);return false;}
        Equal&=TestEqual(TEXT("Legacy adapter executes the same nine actual copies"),Copies,9);
        Equal&=TestFalse(TEXT("Legacy domain is not silently migrated to heap history"),fd2::SourceHeapVm::Present(Story.Vm));
        Equal&=TestFalse(TEXT("Legacy temporary is released by its existing allocation owner"),FFd2DosSourceRaster::IsHeapAllocation(Story.Vm,Temporary));
        fd2::VmMemoryRegion Field;
        if(!FFd2DosSourceRaster::CaptureFieldBacking(Story.Vm,Field,Error)){AddError(Error);return false;}
        Equal&=TestEqual(TEXT("Only the declared59904 viewport and four padding writes are known"),
            static_cast<int32>(std::count(Field.initialized.begin(),Field.initialized.end(),uint8(1))),59908);
        if(!Equal)return false;
    }
    AddInfo(TEXT("Original21D60 controlled component: actual allocator/copy/free,9 complete153216-byte fields and VGA frames, byte masks,45ms release and coarse delivery. Original resource/terrain/FEF1/time leaves are explicit; no natural Title-to-ending or new OS-arena claim."));
    return !HasAnyErrors();
}
#endif
