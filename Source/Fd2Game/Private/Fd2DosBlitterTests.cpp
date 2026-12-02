#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Fd2DosAssets.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2SourceBlitterTest,"Fd2.Dos.SourceBlitterConsumers",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2SourceBlitterTest::RunTest(const FString&)
{
    // Source PCs 4B972, 4B75E, 4B7EA and 4B9E4. Each row contains
    // one literal, one C0 skip run and one dither gap for every DAC index.
    FFd2IndexedImage Im;Im.Width=256;Im.Height=3;
    for(int32 Op=1;Op<=3;++Op) for(int32 I=0;I<256;++I)
    { Im.Indices.Add(I);Im.Coverage.Add(Op==1?255:0);Im.BlitOps.Add(Op==3?0:Op); }
    TArray<uint8> Lut;for(int32 I=0;I<256;++I)Lut.Add(static_cast<uint8>(255-I));
    for(EFd2SourceBlit Mode:{EFd2SourceBlit::Ordinary,EFd2SourceBlit::FieldBase,EFd2SourceBlit::FieldForeground,EFd2SourceBlit::Town})
    {
        FFd2IndexedCanvas C;C.Clear(19);C.BlitSource(Im,4,4,Mode,&Lut);
        for(int32 I=0;I<256;++I)
        {
            const bool Lookup=Mode==EFd2SourceBlit::FieldBase||Mode==EFd2SourceBlit::FieldForeground;
            TestEqual(TEXT("literal keeps every index, including 253/254/255"),C.Pixels()[4*320+4+I],static_cast<uint8>(Lookup?255-I:I));
            const uint8 Skip=Mode==EFd2SourceBlit::FieldBase?236:Mode==EFd2SourceBlit::Town?73:19;
            TestEqual(TEXT("skip uses consumer destination semantics"),C.Pixels()[5*320+4+I],Skip);
            TestEqual(TEXT("dither gap preserves destination"),C.Pixels()[6*320+4+I],static_cast<uint8>(19));
        }
        TestEqual(TEXT("outside clip preserved"),C.Pixels()[4*320+3],static_cast<uint8>(19));
    }
    FFd2IndexedCanvas Clipped;Clipped.Clear(37);Clipped.BlitSource(Im,-255,-1,EFd2SourceBlit::Town);
    TestEqual(TEXT("negative clip retains op row"),Clipped.Pixels()[0],static_cast<uint8>(73));
    TestEqual(TEXT("negative clip retains dither gap"),Clipped.Pixels()[320],static_cast<uint8>(37));
    TestEqual(TEXT("negative clip writes only visible column"),Clipped.Pixels()[1],static_cast<uint8>(37));
    // Independently transcribed 4C0D5 cases: solid, rotated ramp,
    // wrapped ramp, and a negative dword whose low word selects solid.
    const uint8 Ramp3[8]={35,36,37,38,39,32,33,34};
    const uint8 WrappedRamp[8]={253,254,255,0,1,2,3,252};
    for(int32 Packed:{-1,0,255,0x0320,0x01fc,static_cast<int32>(0xffff0021u)})
    {
        FFd2IndexedCanvas C;C.Clear(19);C.Blit(Im,4,4,false,false,Packed);
        for(int32 I=0;I<256;++I)
        {
            const uint8 Expected=Packed==-1?I:Packed==0?0:Packed==255?255:
                Packed==0x0320?Ramp3[I&7]:Packed==0x01fc?WrappedRamp[I&7]:33;
            TestEqual(TEXT("4C0D5 packed color preserves source arithmetic"),C.Pixels()[4*320+4+I],Expected);
            TestEqual(TEXT("packed color leaves skip destination unchanged"),C.Pixels()[5*320+4+I],static_cast<uint8>(19));
            TestEqual(TEXT("packed color leaves dither destination unchanged"),C.Pixels()[6*320+4+I],static_cast<uint8>(19));
        }
    }
    FFd2IndexedImage Row;Row.Width=3;Row.Height=1;Row.Indices={31,32,33};
    FFd2IndexedCanvas Linear;Linear.Clear(19);Linear.BlitLinear(Row,639,640);
    TestEqual(TEXT("640-stride overflow reaches next source row"),Linear.Pixels()[320],static_cast<uint8>(32));
    TestEqual(TEXT("640-stride overflow retains next column"),Linear.Pixels()[321],static_cast<uint8>(33));
    TestEqual(TEXT("offscreen scratch columns are not visible"),Linear.Pixels()[319],static_cast<uint8>(19));
    Linear.Clear(19);Linear.BlitLinear(Row,-1,640);
    TestEqual(TEXT("negative linear destination wraps before viewport"),Linear.Pixels()[0],static_cast<uint8>(32));
    return true;
}
#endif
