#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosField.h"

namespace
{
FString DomainDigest(const uint8* Bytes,int32 Length)
{uint8 Digest[20];FSHA1::HashBuffer(Bytes,Length,Digest);return BytesToHex(Digest,20).ToLower();}
TSharedPtr<FJsonObject> DomainFixture()
{
    FString Text;TSharedPtr<FJsonObject> Json;
    // Work-only cut: promotion to Tests/Core/Fixtures is part of publication.
    if(FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/field-domain/field-domain-source.json"))))
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Json);
    return Json;
}
void DomainTerrain(FFd2IndexedCanvas& C)
{for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)C.Pixel(X+4,Y+4,((X*17+Y*29+(X/7)*3)^((X+Y)/11))&255);}
void DomainUnits(FFd2IndexedCanvas& C)
{for(int32 Y=94;Y<101;++Y)for(int32 X=152;X<160;++X)if((X+Y)%3)C.Pixel(X+4,Y+4,37+(X+Y)%11);}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalFieldBackingTest,"Fd2.Dos.OriginalFieldBacking",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalFieldBackingTest::RunTest(const FString&)
{
    const auto Fixture=DomainFixture();if(!Fixture){AddError(TEXT("Missing field-domain raw ISA fixture"));return false;}
    FFd2DosAssets Assets;FString Error;if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    fd2::ScriptVm Vm;if(!FFd2DosSourceRaster::EnsureFieldBacking(Vm,Error)){AddError(Error);return false;}
    fd2::VmMemoryRegion Snapshot;if(!FFd2DosSourceRaster::CaptureFieldBacking(Vm,Snapshot,Error)){AddError(Error);return false;}
    TestEqual(TEXT("original456x336 extent"),static_cast<int32>(Snapshot.bytes.size()),153216);
    int32 Known=0;for(uint8 Byte:Snapshot.initialized)Known+=Byte!=0;TestEqual(TEXT("malloc is not synthesized as initialized zero"),Known,0);
    FFd2IndexedCanvas Canvas;Canvas.Clear(0x53);
    TestFalse(TEXT("unwritten extra row cannot pass a source copy"),FFd2DosSourceRaster::ImportFieldViewport(Vm,Canvas,193,true,Error));Error.Reset();
    if(!FFd2DosSourceRaster::ImportFieldViewport(Vm,Canvas,193,false,Error)){AddError(Error);return false;}
    TestEqual(TEXT("incomplete import retains incoming presentation"),static_cast<int32>(Canvas.Pixels()[196*320+4]),0x53);
    // These writes are the same VM bytes that production Context35058 owns.
    // b24-replay-bound-result.json separately runs that actual Core owner.
    for(uint32 Offset=0;Offset<FFd2DosSourceRaster::FieldBackingLength;Offset+=4)
        if(!Vm.WriteMemory(FFd2DosSourceRaster::FieldBackingBase+Offset,4,0)){AddError(TEXT("field clear write failed"));return false;}
    TestEqual(TEXT("offscreen clear does not immediately change VGA"),static_cast<int32>(Canvas.Pixels()[4*320+4]),0x53);
    if(!FFd2DosSourceRaster::ImportFieldViewport(Vm,Canvas,193,true,Error)){AddError(Error);return false;}
    TestEqual(TEXT("explicit source import sees cleared193rd row"),static_cast<int32>(Canvas.Pixels()[196*320+4]),0);
    TestEqual(TEXT("source crop retains external VGA border"),static_cast<int32>(Canvas.Pixels()[0]),0x53);
    fd2::Database Data;fd2::SourceRuntimeData Runtime;fd2::Game Game;fd2::SourceRuntimeContext Context;
    if(!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||!FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,Runtime,Error))
    {AddError(Error);return false;}
    const auto Need=[&](fd2::CommandResult R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    if(!Need(Game.LoadDatabase(std::move(Data)))||!Need(Game.NewGame(0,fd2::ChapterId(25)))||!Need(Context.Configure(Game,std::move(Runtime)))||!Need(Context.ReloadField(fd2::MapId(24),true)))return false;
    for(uint32 Address:{0x3a00u,0x39f4u,0x39f8u,0x39fcu,0x3c1fu,0x3c0bu})if(!Need(Context.BindGlobal(Address,4,0)))return false;
    if(!Need(Context.BindGlobal(0x3a40,1,0))||!Need(Context.BindGlobal(0x1a93,4,0xffffffffu))||!Need(Context.BindGlobal(0x3c03,4,24)))return false;
    FFd2DosField Field;Field.Initialize(Assets.Data());Field.SetSourceState(&Context.State());Field.SetSourceContext(&Context);
    Field.SetBackgroundResource(24,1);Field.SetBackgroundAlgorithmMap(24);
    Field.DrawBase(24,{120,0},100.*65536./1193182.,Assets,Canvas,FIntPoint::ZeroValue,193);
    if(!FFd2DosSourceRaster::ExportFieldViewport(Vm,Canvas,193,Error)){AddError(Error);return false;}
    const auto B24=Fixture->GetObjectField(TEXT("b24"));const auto Case=B24->GetArrayField(TEXT("cases"))[1]->AsObject();
    TestEqual(TEXT("actual map24 extra row matches originalF636"),BytesToHex(Canvas.Pixels().GetData()+196*320+4,312).ToLower(),Case->GetStringField(TEXT("row193_hex")));
    FFd2IndexedCanvas Shifted;Shifted.Clear(0x53);
    for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)Shifted.Pixel(X+4,Y+4,Canvas.Pixels()[(Y+5)*320+X+4]);
    TestEqual(TEXT("B24 shifted copy uses actual193rd row"),DomainDigest(Shifted.Pixels().GetData(),64000),Case->GetArrayField(TEXT("copies_sha1"))[1]->AsString());
    // Original1F0F5 caller Y ranges may address the backing margins. The
    //4B634 leaf must not silently clip these writes to a320x200 Canvas.
    const auto* Lut=Assets.Image(TEXT("ui/003/009"));if(!Lut){AddError(TEXT("missing originalLUT9"));return false;}
    for(const auto& Value:Fixture->GetArrayField(TEXT("ellipse_backing_cases")))
    {
        const auto Row=Value->AsObject();Snapshot.address=FFd2DosSourceRaster::FieldBackingBase;Snapshot.writable=true;
        Snapshot.bytes.resize(153216);Snapshot.initialized.assign(153216,1);
        for(int32 I=0;I<153216;++I)Snapshot.bytes[I]=(I*17+(I/456)*29)&255;
        if(!FFd2DosSourceRaster::RestoreFieldBacking(Vm,Snapshot,Error)||
           !FFd2DosSourceRaster::FieldEllipse(Vm,Row->GetIntegerField(TEXT("cx")),Row->GetIntegerField(TEXT("cy")),Row->GetIntegerField(TEXT("radius")),
                Row->GetIntegerField(TEXT("width_numerator")),Row->GetIntegerField(TEXT("start_y")),Row->GetIntegerField(TEXT("end_y")),Lut->Indices,Error)||
           !FFd2DosSourceRaster::CaptureFieldBacking(Vm,Snapshot,Error)){AddError(Error);return false;}
        TestEqual(TEXT("raw full-backing ellipse matches i386"),DomainDigest(Snapshot.bytes.data(),Snapshot.bytes.size()),Row->GetStringField(TEXT("backing_sha1")));
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalSourceRippleTest,"Fd2.Dos.OriginalSourceRipple",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalSourceRippleTest::RunTest(const FString&)
{
    const auto Fixture=DomainFixture();if(!Fixture){AddError(TEXT("Missing field-domain raw ISA fixture"));return false;}
    FFd2DosAssets Assets;FString Error;if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    for(const auto& Value:Fixture->GetArrayField(TEXT("ripple_cases")))
    {
        const auto Row=Value->AsObject();const auto& Actor=Row->GetArrayField(TEXT("actor_cell"));const auto& Camera=Row->GetArrayField(TEXT("camera_cell"));
        fd2::ScriptVm Vm;FFd2IndexedCanvas Frame;Frame.Clear(Row->GetIntegerField(TEXT("initial_vga_index")));
        int32 Terrain=0,Units=0,Full=0,Copies=0;TArray<FString> Sequence;FFd2SourceRippleHost Host;
        Host.DrawField=[&](FFd2IndexedCanvas& C,EFd2FieldEffectDrawPart Part,FString&)
        {
            if(Part==EFd2FieldEffectDrawPart::TerrainOnly){++Terrain;Sequence.Add(TEXT("terrain"));DomainTerrain(C);}
            else if(Part==EFd2FieldEffectDrawPart::UnitsAndForeground){++Units;Sequence.Add(TEXT("units"));DomainUnits(C);}
            else if(Part==EFd2FieldEffectDrawPart::Full){++Full;Sequence.Add(TEXT("full"));DomainTerrain(C);DomainUnits(C);}
            else return false;return true;
        };
        Host.CopyViewport=[&](const FFd2IndexedCanvas& C,int32 Index)
        {
            TestEqual(TEXT("sourcecopy index order"),Index,Copies);++Copies;Sequence.Add(TEXT("copy"));
            if(Index<10)TestEqual(TEXT("1EFE2 original raster copy"),DomainDigest(C.Pixels().GetData(),64000),Row->GetArrayField(TEXT("copies_sha1"))[Index]->AsString());
            else {FFd2IndexedCanvas Expected;Expected.Clear(0x53);DomainTerrain(Expected);DomainUnits(Expected);
                TestEqual(TEXT("finalF3F4 copied only after complete backing"),DomainDigest(C.Pixels().GetData(),64000),DomainDigest(Expected.Pixels().GetData(),64000));}
        };
        if(!FFd2DosFieldEffects::SourceRipple(Vm,Assets,{static_cast<int32>(Actor[0]->AsNumber()),static_cast<int32>(Actor[1]->AsNumber())},
           {static_cast<int32>(Camera[0]->AsNumber()),static_cast<int32>(Camera[1]->AsNumber())},Row->GetIntegerField(TEXT("radius")),Row->GetIntegerField(TEXT("radius_step")),Frame,Host,Error))
        {AddError(Error);return false;}
        TestEqual(TEXT("one sourceF636 snapshot"),Terrain,1);TestEqual(TEXT("tenFEF1 consumers"),Units,10);TestEqual(TEXT("ten ellipse copies and finalF3F4 copy"),Copies,11);TestEqual(TEXT("one finalF3F4"),Full,1);
        TestEqual(TEXT("finalF3F4 after ellipse copies"),Sequence.Last(1),FString(TEXT("full")));
        TestEqual(TEXT("strict finalcopy followsF3F4"),Sequence.Last(),FString(TEXT("copy")));
        for(int32 I=0;I<10;++I){TestEqual(TEXT("units before correspondingcopy"),Sequence[1+I*2],FString(TEXT("units")));TestEqual(TEXT("copy followsunits"),Sequence[2+I*2],FString(TEXT("copy")));}
        fd2::VmMemoryRegion Snapshot;if(!FFd2DosSourceRaster::CaptureFieldBacking(Vm,Snapshot,Error)){AddError(Error);return false;}
        TestEqual(TEXT("temporarymalloc copy does not invent193rd-row bytes"),static_cast<int32>(Snapshot.initialized[0x8088+192*456]),0);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalFieldKnownPixelsTest,"Fd2.Dos.OriginalFieldKnownPixels",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalFieldKnownPixelsTest::RunTest(const FString&)
{
    FString JsonText,Error;TSharedPtr<FJsonObject> Fixture;
    if(!FFileHelper::LoadFileToString(JsonText,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/field-domain/tile-known-source.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText),Fixture))
    {AddError(TEXT("Missing original tile pixel-write fixture"));return false;}
    FFd2DosAssets Assets;if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    const auto* Lookup=Assets.Image(TEXT("ui/003/009"));if(!Lookup){AddError(TEXT("Missing originalLUT9"));return false;}
    for(const auto& V:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto C=V->AsObject();const auto* Image=Assets.Image(C->GetStringField(TEXT("image_key")));
        if(!Image){AddError(TEXT("Missing original map transparency tile"));return false;}
        const bool Prior=C->GetStringField(TEXT("prior"))==TEXT("known");const auto Name=C->GetStringField(TEXT("mode"));
        const auto Mode=Name==TEXT("Ordinary")?EFd2SourceBlit::Ordinary:Name==TEXT("FieldBase")?EFd2SourceBlit::FieldBase:EFd2SourceBlit::FieldForeground;
        FFd2IndexedCanvas Frame;Frame.Clear(0x53);Frame.BeginSourceTracking();
        if(Prior)for(int32 Y=0;Y<24;++Y)for(int32 X=0;X<24;++X)Frame.Pixel(X+4,Y+4,0x53);
        Frame.BlitSource(*Image,4,4,Mode,&Lookup->Indices);
        TArray<uint8> Pixels,Known;
        for(int32 Y=0;Y<24;++Y)for(int32 X=0;X<24;++X)
        {Pixels.Add(Frame.Pixels()[(Y+4)*320+X+4]);Known.Add(Frame.SourceKnownMask()[(Y+4)*320+X+4]);}
        TestEqual(TEXT("tile full pixels match original leaf"),BytesToHex(Pixels.GetData(),Pixels.Num()).ToLower(),C->GetStringField(TEXT("pixels_hex")));
        TestEqual(TEXT("source known follows actual write dependencies"),BytesToHex(Known.GetData(),Known.Num()).ToLower(),C->GetStringField(TEXT("known_mask_hex")));
        fd2::ScriptVm Vm;if(!FFd2DosSourceRaster::EnsureFieldBacking(Vm,Error)){AddError(Error);return false;}
        fd2::VmMemoryRegion S;if(!FFd2DosSourceRaster::CaptureFieldBacking(Vm,S,Error)){AddError(Error);return false;}
        for(int32 Y=0;Y<193;++Y)for(int32 X=0;X<312;++X)
            if(Prior || Y<192 || X>=24){S.bytes[0x8088+Y*456+X]=0x53;S.initialized[0x8088+Y*456+X]=1;}
        if(!FFd2DosSourceRaster::RestoreFieldBacking(Vm,S,Error)){AddError(Error);return false;}
        Frame.Clear(0);
        if(!FFd2DosSourceRaster::ImportFieldViewport(Vm,Frame,193,false,Error)){AddError(Error);return false;}
        Frame.BlitSource(*Image,4,196,Mode,&Lookup->Indices);
        if(!FFd2DosSourceRaster::ExportFieldViewport(Vm,Frame,193,Error) || !FFd2DosSourceRaster::CaptureFieldBacking(Vm,S,Error))
        {AddError(Error);return false;}
        TestEqual(TEXT("193rd row import/draw/export keeps source mask"),BytesToHex(S.initialized.data()+0x8088+192*456,24).ToLower(),C->GetStringField(TEXT("known_mask_hex")).Left(48));
        TestEqual(TEXT("source copy cannot invent193rd-row holes"),FFd2DosSourceRaster::ImportFieldViewport(Vm,Frame,193,true,Error),Prior);
        TestFalse(TEXT("validation does not fault the script machine"),Vm.State().faulted);Error.Reset();
    }
    for(const FString Key:{FString(TEXT("tiles/22/078")),FString(TEXT("tiles/24/036"))})
    {
        fd2::ScriptVm Vm;if(!FFd2DosSourceRaster::EnsureFieldBacking(Vm,Error)){AddError(Error);return false;}
        fd2::VmMemoryRegion S;if(!FFd2DosSourceRaster::CaptureFieldBacking(Vm,S,Error)){AddError(Error);return false;}
        S.bytes.assign(153216,0x53);S.initialized.assign(153216,1);
        if(!FFd2DosSourceRaster::RestoreFieldBacking(Vm,S,Error)){AddError(Error);return false;}
        FFd2IndexedCanvas Frame;Frame.Clear(0x53);
        if(!FFd2DosSourceRaster::ImportFieldViewport(Vm,Frame,192,true,Error)){AddError(Error);return false;}
        const auto* Image=Assets.Image(Key);int32 TerrainCalls=0,CopyCalls=0;FFd2SourceRippleHost Host;
        Host.DrawField=[&](FFd2IndexedCanvas& Target,EFd2FieldEffectDrawPart Part,FString&)
        {
            if(Part==EFd2FieldEffectDrawPart::UnitsAndForeground)return true;
            if(Part!=EFd2FieldEffectDrawPart::TerrainOnly)return false;++TerrainCalls;
            for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)if(X>=24 || Y>=24)Target.Pixel(X+4,Y+4,0x53);
            Target.BlitSource(*Image,4,4,EFd2SourceBlit::Ordinary);return true;
        };
        Host.CopyViewport=[&](const FFd2IndexedCanvas&,int32){++CopyCalls;};
        TestFalse(TEXT("fresh1EFE2 temp may not inherit visible pixel provenance"),FFd2DosFieldEffects::SourceRipple(Vm,Assets,{6,4},{0,0},15,10,Frame,Host,Error));Error.Reset();
        TestEqual(TEXT("terrain drawn once"),TerrainCalls,1);TestEqual(TEXT("unknown source frame never copied"),CopyCalls,0);
        if(!FFd2DosSourceRaster::CaptureFieldBacking(Vm,S,Error)){AddError(Error);return false;}
        for(int32 X=0;X<24;++X)TestEqual(TEXT("fresh temp hole remains unwritten"),S.initialized[0x8088+X],static_cast<uint8>(Image->Coverage[X]!=0));
        TestEqual(TEXT("fresh temp excludes193rd row"),S.initialized[0x8088+192*456],static_cast<uint8>(0));
    }
    FFd2IndexedCanvas C;C.BeginSourceTracking();C.Pixel(4,4,C.Pixels()[4*320+4]);
    TestEqual(TEXT("same-value source write initializes"),static_cast<int32>(C.SourceKnownMask()[4*320+4]),1);
    C.Clear(0);TestEqual(TEXT("hostClear is not source35058"),static_cast<int32>(C.SourceKnownMask()[4*320+4]),0);
    return !HasAnyErrors();
}
#endif
