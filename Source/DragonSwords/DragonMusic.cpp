#include "DragonMusic.h"
#include "DragonSettings.h"
#include "Async/Async.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Sound/SoundGenerator.h"
#include "Sound/SoundClass.h"

THIRD_PARTY_INCLUDES_START
#include "opus.h"
THIRD_PARTY_INCLUDES_END

namespace
{
uint16 Read16(const uint8* P){return uint16(P[0])|(uint16(P[1])<<8);}
uint32 Read32(const uint8* P){return uint32(Read16(P))|(uint32(Read16(P+2))<<16);}
uint64 Read64(const uint8* P){return uint64(Read32(P))|(uint64(Read32(P+4))<<32);}

// Batch 216: RFC 3533 / RFC 7845 OggOpus demuxer backed by UE 5.8's built-in official Xiph.org libopus
// (exact same upstream open-source reference library used by foobar2000). Native 48 kHz stereo with
// sample-accurate OpusHead PreSkip & final-page GranulePosition trimming (0-sample drift).
bool DecodeOpusBytes(TConstArrayView<uint8> Bytes,const FString& Label,TArray<int16>& OutPcm,FString& Error)
{
    const uint8* Raw=Bytes.GetData();
    const int64 TotalBytes=Bytes.Num();
    if(TotalBytes<47 || FMemory::Memcmp(Raw,"OggS",4)!=0)
    {Error=TEXT("Cannot read accepted Opus music: ")+Label;return false;}

    int32 Channels=0;
    int32 PreSkip=0;
    float OutputGainScale=1.f;
    bool bGotHead=false;
    bool bGotTags=false;
    int64 LastGranulePos=-1;
    uint32 StreamSerial=0;
    bool bHaveSerial=false;

    OpusDecoder* Decoder=nullptr;
    ON_SCOPE_EXIT{if(Decoder)opus_decoder_destroy(Decoder);};

    TArray<uint8> Packet;
    Packet.Reserve(8192);
    TArray<int16> FrameBuf;
    FrameBuf.SetNumUninitialized(5760*2); // Max Opus frame: 120 ms @ 48 kHz stereo
    OutPcm.Reset();

    auto ProcessPacket=[&](bool bIsHeaderOrAudio)->bool
    {
        if(!bGotHead)
        {
            if(Packet.Num()<19 || FMemory::Memcmp(Packet.GetData(),"OpusHead",8)!=0)
            {Error=TEXT("Invalid OggOpus OpusHead packet: ")+Label;return false;}
            const uint8 Ver=Packet[8];
            Channels=Packet[9];
            PreSkip=int32(Read16(Packet.GetData()+10));
            const int16 GainQ8=int16(Read16(Packet.GetData()+16));
            const uint8 ChannelMapping=Packet[18];
            if((Ver&0xF0u)!=0 || Channels!=2 || ChannelMapping!=0)
            {Error=TEXT("OggOpus music must be 48 kHz stereo mapping-family 0: ")+Label;return false;}
            if(GainQ8!=0)
            {
                OutputGainScale=FMath::Pow(10.f,float(GainQ8)/(20.f*256.f));
            }
            int OpusErr=OPUS_OK;
            Decoder=opus_decoder_create(48000,2,&OpusErr);
            if(!Decoder || OpusErr!=OPUS_OK)
            {Error=FString::Printf(TEXT("opus_decoder_create failed (%d): %s"),OpusErr,*Label);return false;}
            bGotHead=true;
            return true;
        }
        if(!bGotTags)
        {
            if(Packet.Num()<8 || FMemory::Memcmp(Packet.GetData(),"OpusTags",8)!=0)
            {Error=TEXT("Invalid OggOpus OpusTags packet: ")+Label;return false;}
            bGotTags=true;
            return true;
        }
        const int DecodedFrames=opus_decode(Decoder,Packet.GetData(),int(Packet.Num()),FrameBuf.GetData(),5760,0);
        if(DecodedFrames<0)
        {Error=FString::Printf(TEXT("opus_decode failed (%d): %s"),DecodedFrames,*Label);return false;}
        const int32 Base=OutPcm.AddUninitialized(DecodedFrames*2);
        int16* Dst=OutPcm.GetData()+Base;
        if(FMath::IsNearlyEqual(OutputGainScale,1.f))
        {
            FMemory::Memcpy(Dst,FrameBuf.GetData(),size_t(DecodedFrames)*2*sizeof(int16));
        }
        else
        {
            const int32 SampleCount=DecodedFrames*2;
            for(int32 S=0;S<SampleCount;++S)
            {
                Dst[S]=int16(FMath::Clamp(FMath::RoundToInt(float(FrameBuf[S])*OutputGainScale),-32768,32767));
            }
        }
        return true;
    };

    int64 Pos=0;
    while(Pos+27<=TotalBytes)
    {
        if(FMemory::Memcmp(Raw+Pos,"OggS",4)!=0)
        {Error=TEXT("Corrupt Ogg page sync: ")+Label;return false;}
        if(Raw[Pos+4]!=0)
        {Error=TEXT("Unsupported Ogg stream version: ")+Label;return false;}
        const uint8 HeaderType=Raw[Pos+5];
        const int64 GranulePos=int64(Read64(Raw+Pos+6));
        const uint32 Serial=Read32(Raw+Pos+14);
        const int32 NumSegs=Raw[Pos+26];
        if(Pos+27+NumSegs>TotalBytes)
        {Error=TEXT("Truncated Ogg segment table: ")+Label;return false;}
        const uint8* Lacing=Raw+Pos+27;
        int64 BodyLen=0;
        for(int32 I=0;I<NumSegs;++I)BodyLen+=Lacing[I];
        const int64 BodyStart=Pos+27+NumSegs;
        if(BodyStart+BodyLen>TotalBytes)
        {Error=TEXT("Truncated Ogg page body: ")+Label;return false;}

        if(!bHaveSerial){StreamSerial=Serial;bHaveSerial=true;}
        if(Serial==StreamSerial)
        {
            if(GranulePos>=0 && bGotTags)
            {
                LastGranulePos=GranulePos;
            }
            if((HeaderType&0x01u)==0 && !Packet.IsEmpty())
            {
                Packet.Reset();
            }
            int64 BodyOff=BodyStart;
            for(int32 I=0;I<NumSegs;++I)
            {
                const uint8 SegLen=Lacing[I];
                if(SegLen>0)
                {
                    const int32 OldNum=Packet.Num();
                    Packet.AddUninitialized(SegLen);
                    FMemory::Memcpy(Packet.GetData()+OldNum,Raw+BodyOff,SegLen);
                    BodyOff+=SegLen;
                }
                if(SegLen<255)
                {
                    if(!ProcessPacket(true))return false;
                    Packet.Reset();
                }
            }
        }
        Pos=BodyStart+BodyLen;
        if((HeaderType&0x04u)!=0 && Serial==StreamSerial)
        {
            break; // End of logical Opus bitstream
        }
    }

    if(!bGotHead || !bGotTags || OutPcm.IsEmpty())
    {Error=TEXT("Incomplete OggOpus stream: ")+Label;return false;}

    const int64 DecodedStereoFrames=OutPcm.Num()/2;
    const int64 StartFrame=FMath::Clamp<int64>(PreSkip,0,DecodedStereoFrames);
    int64 EndFrame=DecodedStereoFrames;
    if(LastGranulePos>=0)
    {
        // RFC 7845: GranulePos counts 48 kHz samples INCLUDING PreSkip!
        EndFrame=FMath::Clamp<int64>(LastGranulePos,StartFrame,DecodedStereoFrames);
    }
    const int64 KeepFrames=EndFrame-StartFrame;
    if(KeepFrames<=0)
    {Error=TEXT("OggOpus stream yielded zero audio frames after PreSkip trim: ")+Label;return false;}
    if(StartFrame>0)
    {
        FMemory::Memmove(OutPcm.GetData(),OutPcm.GetData()+StartFrame*2,size_t(KeepFrames)*2*sizeof(int16));
    }
    OutPcm.SetNum(int32(KeepFrames*2),EAllowShrinking::No);
    return true;
}

bool DecodeWaveBytes(TConstArrayView<uint8> Bytes,const FString& Label,TArray<int16>& Pcm,FString& Error)
{
    if(Bytes.Num()<12 || FMemory::Memcmp(Bytes.GetData(),"RIFF",4) || FMemory::Memcmp(Bytes.GetData()+8,"WAVE",4))
    {Error=TEXT("Cannot read accepted music: ")+Label;return false;}
    int64 Offset=12;bool Format=false;const uint8* Data=nullptr;uint32 Size=0;
    while(Offset+8<=Bytes.Num())
    {
        const uint8* Header=Bytes.GetData()+Offset;const uint32 Length=Read32(Header+4);Offset+=8;
        if(Length>uint64(Bytes.Num()-Offset)){Error=TEXT("Truncated music WAVE: ")+Label;return false;}
        const uint8* Body=Bytes.GetData()+Offset;
        if(!FMemory::Memcmp(Header,"fmt ",4) && Length>=16)
            Format=Read16(Body)==1 && Read16(Body+2)==2 && Read32(Body+4)==48000 && Read16(Body+14)==16;
        else if(!FMemory::Memcmp(Header,"data",4)){Data=Body;Size=Length;}
        Offset+=int64(Length)+(Length&1);
    }
    if(!Format || !Data || Size==0 || Size%4){Error=TEXT("Music must be accepted 48 kHz stereo PCM16: ")+Label;return false;}
    Pcm.SetNumUninitialized(Size/2);
    for(int32 I=0;I<Pcm.Num();++I)Pcm[I]=int16(Read16(Data+I*2));
    return true;
}

struct FDragonFlacBitReader
{
    const uint8* Data=nullptr;
    int64 Size=0;
    int64 BytePos=0;
    uint64 Buf=0;
    int32 Bits=0;
    bool bOverflow=false;

    FDragonFlacBitReader(const uint8* InData,int64 InSize):Data(InData),Size(InSize){}

    FORCEINLINE void Refill()
    {
        while(Bits<=56 && BytePos<Size)
        {
            Buf=(Buf<<8)|uint64(Data[BytePos++]);
            Bits+=8;
        }
    }
    FORCEINLINE uint64 ReadUInt(int32 N)
    {
        if(N==0)return 0;
        Refill();
        if(Bits<N){bOverflow=true;return 0;}
        Bits-=N;
        const uint64 Mask=(N==64)?~uint64(0):((uint64(1)<<N)-1);
        return (Buf>>Bits)&Mask;
    }
    FORCEINLINE int64 ReadSInt(int32 N)
    {
        const uint64 U=ReadUInt(N);
        const int32 Shift=64-N;
        return int64(U<<Shift)>>Shift;
    }
    FORCEINLINE int64 ReadRiceSigned(int32 Param)
    {
        uint64 Quotient=0;
        for(;;)
        {
            Refill();
            if(Bits==0){bOverflow=true;return 0;}
            const uint64 TopAligned=Buf<<(64-Bits);
            if(TopAligned==0)
            {
                Quotient+=uint64(Bits);
                Bits=0;
                if(BytePos>=Size){bOverflow=true;return 0;}
                continue;
            }
            const int32 LeadingZeros=int32(FMath::CountLeadingZeros64(TopAligned));
            Quotient+=uint64(LeadingZeros);
            Bits-=(LeadingZeros+1);
            break;
        }
        const uint64 Remainder=ReadUInt(Param);
        const uint64 Unsigned=(Quotient<<Param)|Remainder;
        return int64((Unsigned>>1)^(~(Unsigned&1)+1));
    }
    FORCEINLINE void AlignToByte()
    {
        const int32 Rem=Bits&7;
        if(Rem>0)Bits-=Rem;
    }
    FORCEINLINE int64 CurrentByteOffset()const{return BytePos-(Bits>>3);}
};

bool DecodeFlacSubframe(FDragonFlacBitReader& BR,int32 BlockSize,int32 SubBits,TArray<int64>& Out,FString& Error)
{
    if(BR.ReadUInt(1)!=0){Error=TEXT("Corrupt FLAC subframe padding bit");return false;}
    const int32 Type=int32(BR.ReadUInt(6));
    int32 Wasted=0;
    if(BR.ReadUInt(1)!=0)
    {
        Wasted=1;
        while(BR.ReadUInt(1)==0)
        {
            if(BR.bOverflow || ++Wasted>32){Error=TEXT("Invalid FLAC wasted bits");return false;}
        }
    }
    const int32 EffBits=SubBits-Wasted;
    if(EffBits<=0 || EffBits>33){Error=TEXT("Invalid FLAC effective sample width");return false;}
    Out.SetNumUninitialized(BlockSize);

    auto DecodeResiduals=[&](int32 PredOrder)->bool
    {
        const int32 Method=int32(BR.ReadUInt(2));
        if(Method>1){Error=TEXT("Unsupported FLAC residual method");return false;}
        const int32 ParamBits=(Method==0)?4:5;
        const int32 EscapeParam=(Method==0)?15:31;
        const int32 PartOrder=int32(BR.ReadUInt(4));
        const int32 NumParts=1<<PartOrder;
        if((BlockSize%NumParts)!=0 || (BlockSize>>PartOrder)<PredOrder)
        {Error=TEXT("Invalid FLAC residual partition order");return false;}
        int32 SampleIdx=PredOrder;
        for(int32 P=0;P<NumParts;++P)
        {
            const int32 Count=(PartOrder==0)?(BlockSize-PredOrder):((P==0)?((BlockSize>>PartOrder)-PredOrder):(BlockSize>>PartOrder));
            const int32 Param=int32(BR.ReadUInt(ParamBits));
            if(Param<EscapeParam)
            {
                for(int32 I=0;I<Count;++I)Out[SampleIdx++]=BR.ReadRiceSigned(Param);
            }
            else
            {
                const int32 RawBits=int32(BR.ReadUInt(5));
                if(RawBits==0){for(int32 I=0;I<Count;++I)Out[SampleIdx++]=0;}
                else{for(int32 I=0;I<Count;++I)Out[SampleIdx++]=BR.ReadSInt(RawBits);}
            }
            if(BR.bOverflow){Error=TEXT("Truncated FLAC residual partition");return false;}
        }
        return SampleIdx==BlockSize;
    };

    if(Type==0)
    {
        const int64 Val=BR.ReadSInt(EffBits);
        for(int32 I=0;I<BlockSize;++I)Out[I]=Val;
    }
    else if(Type==1)
    {
        for(int32 I=0;I<BlockSize;++I)Out[I]=BR.ReadSInt(EffBits);
    }
    else if(Type>=8 && Type<=12)
    {
        const int32 Order=Type-8;
        if(Order>BlockSize){Error=TEXT("FLAC fixed predictor order exceeds block size");return false;}
        for(int32 I=0;I<Order;++I)Out[I]=BR.ReadSInt(EffBits);
        if(!DecodeResiduals(Order))return false;
        switch(Order)
        {
        case 0: break;
        case 1: for(int32 I=1;I<BlockSize;++I)Out[I]+=Out[I-1];break;
        case 2: for(int32 I=2;I<BlockSize;++I)Out[I]+=2*Out[I-1]-Out[I-2];break;
        case 3: for(int32 I=3;I<BlockSize;++I)Out[I]+=3*Out[I-1]-3*Out[I-2]+Out[I-3];break;
        case 4: for(int32 I=4;I<BlockSize;++I)Out[I]+=4*Out[I-1]-6*Out[I-2]+4*Out[I-3]-Out[I-4];break;
        }
    }
    else if(Type>=32 && Type<=63)
    {
        const int32 Order=Type-31;
        if(Order>BlockSize){Error=TEXT("FLAC LPC predictor order exceeds block size");return false;}
        for(int32 I=0;I<Order;++I)Out[I]=BR.ReadSInt(EffBits);
        const int32 Precision=int32(BR.ReadUInt(4))+1;
        if(Precision==16){Error=TEXT("Invalid FLAC LPC precision");return false;}
        const int32 Shift=int32(BR.ReadSInt(5));
        int64 Coeffs[32];
        for(int32 K=0;K<Order;++K)Coeffs[K]=BR.ReadSInt(Precision);
        if(!DecodeResiduals(Order))return false;
        if(Shift>=0)
        {
            for(int32 I=Order;I<BlockSize;++I)
            {
                int64 Sum=0;
                for(int32 K=0;K<Order;++K)Sum+=Coeffs[K]*Out[I-1-K];
                Out[I]+=(Sum>>Shift);
            }
        }
        else
        {
            const int32 LeftShift=-Shift;
            for(int32 I=Order;I<BlockSize;++I)
            {
                int64 Sum=0;
                for(int32 K=0;K<Order;++K)Sum+=Coeffs[K]*Out[I-1-K];
                Out[I]+=(Sum<<LeftShift);
            }
        }
    }
    else
    {
        Error=TEXT("Reserved FLAC subframe type");
        return false;
    }

    if(BR.bOverflow){Error=TEXT("Truncated FLAC subframe");return false;}
    if(Wasted>0){for(int32 I=0;I<BlockSize;++I)Out[I]<<=Wasted;}
    return true;
}

bool DecodeFlacBytes(TConstArrayView<uint8> Bytes,const FString& Label,TArray<int16>& OutPcm,FString& Error)
{
    if(Bytes.Num()<42 || FMemory::Memcmp(Bytes.GetData(),"fLaC",4)!=0)
    {Error=TEXT("Cannot read accepted FLAC music: ")+Label;return false;}
    const uint8* Raw=Bytes.GetData();
    const int64 TotalBytes=Bytes.Num();
    int64 Pos=4;
    bool bGotStreamInfo=false;
    int64 TotalSamples=0;
    for(;;)
    {
        if(Pos+4>TotalBytes){Error=TEXT("Truncated FLAC metadata: ")+Label;return false;}
        const bool bLast=(Raw[Pos]&0x80)!=0;
        const uint8 BlockType=Raw[Pos]&0x7F;
        const int64 BlockLen=(int64(Raw[Pos+1])<<16)|(int64(Raw[Pos+2])<<8)|int64(Raw[Pos+3]);
        Pos+=4;
        if(BlockType==127 || Pos+BlockLen>TotalBytes){Error=TEXT("Invalid FLAC metadata block: ")+Label;return false;}
        if(BlockType==0)
        {
            if(BlockLen<34){Error=TEXT("Invalid FLAC STREAMINFO: ")+Label;return false;}
            const uint8* S=Raw+Pos;
            const int32 SampleRate=(int32(S[10])<<12)|(int32(S[11])<<4)|(int32(S[12])>>4);
            const int32 Channels=((int32(S[12])>>1)&0x7)+1;
            const int32 BitsPerSample=(((int32(S[12])&0x1)<<4)|(int32(S[13])>>4))+1;
            TotalSamples=(int64(S[13]&0x0F)<<32)|(int64(S[14])<<24)|(int64(S[15])<<16)|(int64(S[16])<<8)|int64(S[17]);
            if(SampleRate!=48000 || Channels!=2 || BitsPerSample!=16)
            {Error=TEXT("FLAC music must be 48 kHz stereo PCM16: ")+Label;return false;}
            bGotStreamInfo=true;
        }
        Pos+=BlockLen;
        if(bLast)break;
    }
    if(!bGotStreamInfo){Error=TEXT("FLAC missing STREAMINFO: ")+Label;return false;}

    OutPcm.Reset();
    if(TotalSamples>0)OutPcm.Reserve(int32(TotalSamples*2));

    FDragonFlacBitReader BR(Raw+Pos,TotalBytes-Pos);
    TArray<int64> Ch0,Ch1;
    int64 DecodedFrames=0;

    while(BR.CurrentByteOffset()<BR.Size)
    {
        if(TotalSamples>0 && DecodedFrames>=TotalSamples)break;
        BR.AlignToByte();
        if(BR.CurrentByteOffset()>=BR.Size)break;

        const uint64 SyncAndStrat=BR.ReadUInt(16);
        if(BR.bOverflow || (SyncAndStrat&0xFFFEu)!=0xFFF8u)
        {Error=TEXT("Invalid FLAC frame sync: ")+Label;return false;}
        const int32 BlockSizeCode=int32(BR.ReadUInt(4));
        const int32 SampleRateCode=int32(BR.ReadUInt(4));
        const int32 ChanAssign=int32(BR.ReadUInt(4));
        const int32 SampleSizeCode=int32(BR.ReadUInt(3));
        if(BR.ReadUInt(1)!=0 || (SampleSizeCode!=0 && SampleSizeCode!=4))
        {Error=TEXT("Invalid FLAC frame header fields: ")+Label;return false;}

        const uint64 First=BR.ReadUInt(8);
        if((First&0x80u)!=0)
        {
            int32 Extra=0;uint64 Mask=0x40u;
            while((First&Mask)!=0){++Extra;Mask>>=1;}
            if(Extra==0 || Extra>6){Error=TEXT("Invalid FLAC UTF-8 coded number: ")+Label;return false;}
            for(int32 I=0;I<Extra;++I)
            {
                if((BR.ReadUInt(8)&0xC0u)!=0x80u){Error=TEXT("Invalid FLAC UTF-8 continuation: ")+Label;return false;}
            }
        }

        int32 BlockSize=0;
        if(BlockSizeCode==1)BlockSize=192;
        else if(BlockSizeCode>=2 && BlockSizeCode<=5)BlockSize=576<<(BlockSizeCode-2);
        else if(BlockSizeCode==6)BlockSize=int32(BR.ReadUInt(8))+1;
        else if(BlockSizeCode==7)BlockSize=int32(BR.ReadUInt(16))+1;
        else if(BlockSizeCode>=8 && BlockSizeCode<=15)BlockSize=256<<(BlockSizeCode-8);
        else{Error=TEXT("Invalid FLAC block size code: ")+Label;return false;}

        if(SampleRateCode==12)(void)BR.ReadUInt(8);
        else if(SampleRateCode==13 || SampleRateCode==14)(void)BR.ReadUInt(16);
        else if(SampleRateCode==15){Error=TEXT("Invalid FLAC sample rate code: ")+Label;return false;}

        (void)BR.ReadUInt(8); // Frame header CRC-8
        if(BR.bOverflow){Error=TEXT("Truncated FLAC frame header: ")+Label;return false;}

        int32 Bits0=16,Bits1=16;
        if(ChanAssign==1){Bits0=16;Bits1=16;}
        else if(ChanAssign==8){Bits0=16;Bits1=17;}
        else if(ChanAssign==9){Bits0=17;Bits1=16;}
        else if(ChanAssign==10){Bits0=16;Bits1=17;}
        else{Error=TEXT("Unsupported FLAC stereo channel assignment: ")+Label;return false;}

        if(!DecodeFlacSubframe(BR,BlockSize,Bits0,Ch0,Error) || !DecodeFlacSubframe(BR,BlockSize,Bits1,Ch1,Error))
        {Error+=TEXT(" (")+Label+TEXT(")");return false;}

        BR.AlignToByte();
        (void)BR.ReadUInt(16); // Frame footer CRC-16
        if(BR.bOverflow){Error=TEXT("Truncated FLAC frame footer: ")+Label;return false;}

        const int32 Base=OutPcm.AddUninitialized(BlockSize*2);
        int16* Dst=OutPcm.GetData()+Base;
        if(ChanAssign==1)
        {
            for(int32 I=0;I<BlockSize;++I){Dst[I*2+0]=int16(Ch0[I]);Dst[I*2+1]=int16(Ch1[I]);}
        }
        else if(ChanAssign==8)
        {
            for(int32 I=0;I<BlockSize;++I){const int64 L=Ch0[I];Dst[I*2+0]=int16(L);Dst[I*2+1]=int16(L-Ch1[I]);}
        }
        else if(ChanAssign==9)
        {
            for(int32 I=0;I<BlockSize;++I){const int64 R=Ch1[I];Dst[I*2+0]=int16(R+Ch0[I]);Dst[I*2+1]=int16(R);}
        }
        else
        {
            for(int32 I=0;I<BlockSize;++I)
            {
                const int64 Side=Ch1[I];
                const int64 Mid=(Ch0[I]<<1)|(Side&1);
                Dst[I*2+0]=int16((Mid+Side)>>1);
                Dst[I*2+1]=int16((Mid-Side)>>1);
            }
        }
        DecodedFrames+=BlockSize;
    }

    if(OutPcm.IsEmpty() || (TotalSamples>0 && DecodedFrames!=TotalSamples))
    {Error=TEXT("FLAC decoded sample count mismatch: ")+Label;return false;}
    return true;
}

class FDragonMusicGenerator final : public ISoundGenerator
{
public:
    explicit FDragonMusicGenerator(TSharedPtr<const FDragonMusicPcm,ESPMode::ThreadSafe> In):Pcm(MoveTemp(In)){}
    virtual int32 OnGenerateAudio(float* Out,int32 Count)override
    {
        FMemory::Memzero(Out,Count*sizeof(float));
        if(!Pcm || bFinished || Pcm->Intro.IsEmpty())return Count;
        if(!Pcm->Loop.IsEmpty())
        {
            for(int32 I=0;I<Count;++I)
            {
                const auto* Part=bLoop?&Pcm->Loop:&Pcm->Intro;
                if(Cursor>=Part->Num())
                {
                    bLoop=true;Cursor=0;Part=&Pcm->Loop;
                }
                Out[I]=(*Part)[Cursor++]/32768.f;
            }
            return Count;
        }
        for(int32 I=0;I<Count;++I)
        {
            if(Cursor<Pcm->Intro.Num())
            {
                Out[I]=Pcm->Intro[Cursor++]/32768.f;
                if(Cursor>=Pcm->Intro.Num() && !Pcm->bRepeatAfterGap){bFinished=true;break;}
            }
            else if(!Pcm->bRepeatAfterGap)
            {
                bFinished=true;break;
            }
            else if(GapCursor<Pcm->GapSamples)
            {
                Out[I]=0.f;
                ++GapCursor;
            }
            else
            {
                Cursor=0;GapCursor=0;
                Out[I]=Pcm->Intro[Cursor++]/32768.f;
            }
        }
        return Count;
    }
    virtual int32 GetNumChannels()const override{return Pcm?Pcm->Channels:2;}
    virtual bool IsFinished()const override{return !Pcm || bFinished;}
private:
    TSharedPtr<const FDragonMusicPcm,ESPMode::ThreadSafe> Pcm;
    int32 Cursor=0,GapCursor=0;
    bool bLoop=false,bFinished=false;
};
}

bool DragonDecodeMusicBytes(TConstArrayView<uint8> Bytes,TArray<int16>& OutPcm,FString& OutError)
{
    if(Bytes.Num()>=4 && FMemory::Memcmp(Bytes.GetData(),"OggS",4)==0)
        return DecodeOpusBytes(Bytes,TEXT("<memory:opus>"),OutPcm,OutError);
    if(Bytes.Num()>=4 && FMemory::Memcmp(Bytes.GetData(),"fLaC",4)==0)
        return DecodeFlacBytes(Bytes,TEXT("<memory:flac>"),OutPcm,OutError);
    if(Bytes.Num()>=12 && FMemory::Memcmp(Bytes.GetData(),"RIFF",4)==0)
        return DecodeWaveBytes(Bytes,TEXT("<memory:wave>"),OutPcm,OutError);
    OutError=TEXT("Unrecognized music container magic (expected OggS/Opus, fLaC, or RIFF/WAVE)");
    return false;
}

bool DragonReadMusicPcm(const FString& RequestedPath,TArray<int16>& OutPcm,FString& OutError)
{
    TArray<uint8> Bytes;
    FString LoadedPath=RequestedPath;
    if(FPaths::GetExtension(RequestedPath).Equals(TEXT("wav"),ESearchCase::IgnoreCase))
    {
        const FString OpusCandidate=FPaths::ChangeExtension(RequestedPath,TEXT("opus"));
        if(FFileHelper::LoadFileToArray(Bytes,*OpusCandidate))
        {
            LoadedPath=OpusCandidate;
        }
        else
        {
            const FString FlacCandidate=FPaths::ChangeExtension(RequestedPath,TEXT("flac"));
            if(FFileHelper::LoadFileToArray(Bytes,*FlacCandidate))
                LoadedPath=FlacCandidate;
        }
    }
    if(Bytes.IsEmpty() && !FFileHelper::LoadFileToArray(Bytes,*RequestedPath))
    {
        OutError=TEXT("Cannot read accepted music: ")+RequestedPath;
        return false;
    }
    if(Bytes.Num()>=4 && FMemory::Memcmp(Bytes.GetData(),"OggS",4)==0)
        return DecodeOpusBytes(Bytes,LoadedPath,OutPcm,OutError);
    if(Bytes.Num()>=4 && FMemory::Memcmp(Bytes.GetData(),"fLaC",4)==0)
        return DecodeFlacBytes(Bytes,LoadedPath,OutPcm,OutError);
    return DecodeWaveBytes(Bytes,LoadedPath,OutPcm,OutError);
}

void UDragonMusicWave::SetPcm(TSharedPtr<const FDragonMusicPcm,ESPMode::ThreadSafe> InPcm)
{
    Pcm=MoveTemp(InPcm);SetSampleRate(Pcm->Rate);NumChannels=Pcm->Channels;
    bLooping=!Pcm->Loop.IsEmpty() || Pcm->bRepeatAfterGap;
    Duration=bLooping?INDEFINITELY_LOOPING_DURATION:float(Pcm->Intro.Num())/(Pcm->Rate*Pcm->Channels);
    SoundGroup=SOUNDGROUP_Music;VirtualizationMode=EVirtualizationMode::PlayWhenSilent;
}
ISoundGeneratorPtr UDragonMusicWave::CreateSoundGenerator(const FSoundGeneratorInitParams&)
{return MakeGenerator();}
ISoundGeneratorPtr UDragonMusicWave::MakeGenerator()const
{return MakeShared<FDragonMusicGenerator,ESPMode::ThreadSafe>(Pcm);}

void UDragonMusic::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);FString Text;
    if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("Remake/Data/music.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Manifest))LastError=TEXT("Missing accepted music manifest");
    else
    {
        double GainDb=-6.0;
        if(Manifest->TryGetNumberField(TEXT("runtime_gain_db"),GainDb))
            RuntimeGainLinear=FMath::Pow(10.f,float(GainDb)/20.f);
    }
    MusicSoundClass=LoadObject<USoundClass>(nullptr,TEXT("/Game/Shared/Audio/SC_Music.SC_Music"));
    bMutedDevice=FParse::Param(FCommandLine::Get(),TEXT("NoSound"));
    TickHandle=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this,&UDragonMusic::Tick));
}
void UDragonMusic::Deinitialize()
{
    ++RequestGeneration;FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
    bPendingVoiceSpawn=false;PendingFadeSeconds=0.f;
    if(Voice){Voice->Stop();Voice->DestroyComponent();}Voice=nullptr;Wave=nullptr;MusicSoundClass=nullptr;
    for(const auto& V:FadingVoices)if(IsValid(V)){V->Stop();V->DestroyComponent();}FadingVoices.Empty();
    Super::Deinitialize();
}
float UDragonMusic::EffectiveVolume()const
{
    const UDragonSettings* Settings=GetGameInstance()?GetGameInstance()->GetSubsystem<UDragonSettings>():nullptr;
    const float UserGain=Settings?Settings->MusicGain():1.f;
    const USoundClass* SC=Wave&&Wave->SoundClassObject?Wave->SoundClassObject.Get():MusicSoundClass.Get();
    // Apply accepted fd2-ost-v2 -6 dB headroom if SC_Music itself is still at unity (>= 0.95).
    const float ClassVol=SC?SC->Properties.Volume:1.f;
    return UserGain*(ClassVol>=0.95f?RuntimeGainLinear:1.f);
}
UWorld* UDragonMusic::GetReadyAudioWorld()const
{
#if WITH_DEV_AUTOMATION_TESTS
    UWorld* World=TestOverrideWorld.IsValid()?TestOverrideWorld.Get():(GetGameInstance()?GetGameInstance()->GetWorld():nullptr);
#else
    UWorld* World=GetGameInstance()?GetGameInstance()->GetWorld():nullptr;
#endif
    if(!World || World->bIsTearingDown || !World->bAllowAudioPlayback || World->IsNetMode(NM_DedicatedServer))
        return nullptr;
    if(!GEngine || !GEngine->UseSound() || !World->GetAudioDevice().IsValid())
        return nullptr;
    return World;
}
bool UDragonMusic::SpawnVoiceInWorld(UWorld* World,float FadeSeconds)
{
    if(!World || !Wave)return false;
    UAudioComponent* NewVoice=UGameplayStatics::CreateSound2D(World,Wave,EffectiveVolume(),1.f,0.f,nullptr,true,false);
    if(!NewVoice)
    {
        LastError=TEXT("Audio mixer could not create music voice");
        return false;
    }
    Voice=NewVoice;
    if(FadeSeconds>0.f)Voice->FadeIn(FadeSeconds);
    else Voice->Play(0.f);
    bPendingVoiceSpawn=false;
    PendingFadeSeconds=0.f;
    LastError.Empty();
    ++VoiceSpawnCount;
    return true;
}
void UDragonMusic::Play(const FString& Key,float FadeSeconds)
{
    // A chapter's map, close-up battle, story dialogue and return share this one continuous voice.
    const bool bAlreadyActive=
        bLoading ||
        bMutedDevice ||
        (bPendingVoiceSpawn && Current==Key && Wave!=nullptr) ||
        (Current==Key && IsValid(Voice) && Voice->IsPlaying());
    if(Key==Requested && bAlreadyActive)
    {
        if(Current==Key && (bPendingVoiceSpawn || (IsValid(Voice) && Voice->IsPlaying())))
            LastError.Empty();
        return;
    }
    const TSharedPtr<FJsonObject>* Track=nullptr;
    if(!Manifest || !Manifest->GetObjectField(TEXT("tracks"))->TryGetObjectField(Key,Track))
    {LastError=TEXT("Unregistered music route: ")+Key;return;}
    Requested=Key;LastError.Empty();bLoading=true;bPendingVoiceSpawn=false;PendingFadeSeconds=0.f;const int32 Generation=++RequestGeneration;
    const bool Looping=(*Track)->GetBoolField(TEXT("looping"));
    bool bRepeatAfterGap=false;(*Track)->TryGetBoolField(TEXT("repeat_after_gap"),bRepeatAfterGap);
    double DefaultGap=30.0;if(Manifest)Manifest->TryGetNumberField(TEXT("gap_seconds"),DefaultGap);
    double TrackGap=DefaultGap;(*Track)->TryGetNumberField(TEXT("gap_seconds"),TrackGap);
    const int32 GapSamples=bRepeatAfterGap?FMath::Max(0,FMath::RoundToInt(float(TrackGap)*48000.f)*2):0;
    const FString Intro=FPaths::ProjectContentDir()/(*Track)->GetObjectField(Looping?TEXT("intro"):TEXT("full"))->GetStringField(TEXT("path"));
    const FString Loop=Looping?FPaths::ProjectContentDir()/(*Track)->GetObjectField(TEXT("loop"))->GetStringField(TEXT("path")):FString();
    TWeakObjectPtr<UDragonMusic> Weak(this);
    Async(EAsyncExecution::ThreadPool,[Weak,Key,Generation,Intro,Loop,GapSamples,bRepeatAfterGap,FadeSeconds]
    {
        auto Pcm=MakeShared<FDragonMusicPcm,ESPMode::ThreadSafe>();FString Error;
        Pcm->GapSamples=GapSamples;Pcm->bRepeatAfterGap=bRepeatAfterGap;
        if(DragonReadMusicPcm(Intro,Pcm->Intro,Error) && !Loop.IsEmpty())DragonReadMusicPcm(Loop,Pcm->Loop,Error);
        AsyncTask(ENamedThreads::GameThread,[Weak,Key,Generation,Pcm,Error,FadeSeconds]
        {if(auto* Self=Weak.Get())Self->Commit(Key,Generation,Pcm,Error,FadeSeconds);});
    });
}
void UDragonMusic::Commit(const FString& Key,int32 Generation,TSharedPtr<const FDragonMusicPcm,ESPMode::ThreadSafe> Pcm,const FString& Error,float FadeSeconds)
{
    if(Generation!=RequestGeneration)return;
    bLoading=false;LastError=Error;if(!Error.IsEmpty()){UE_LOG(LogTemp,Error,TEXT("Music: %s"),*Error);return;}
    if(Voice){Voice->FadeOut(FadeSeconds,0);FadingVoices.Add(Voice);}Voice=nullptr;
    Wave=NewObject<UDragonMusicWave>(this);Wave->SetPcm(Pcm);Current=Key;
    if(!MusicSoundClass)MusicSoundClass=LoadObject<USoundClass>(nullptr,TEXT("/Game/Shared/Audio/SC_Music.SC_Music"));
    Wave->SoundClassObject=MusicSoundClass;
    ResidentPcmBytes=int64(Pcm->Intro.Num()+Pcm->Loop.Num())*sizeof(int16);
    ++CommitCount;
    bPendingVoiceSpawn=false;PendingFadeSeconds=0.f;
    if(!bMutedDevice)
    {
        if(UWorld* World=GetReadyAudioWorld())
        {
            SpawnVoiceInWorld(World,FadeSeconds);
        }
        else
        {
            // Async decode completed during LoadMap world teardown/registration gap;
            // defer spawning cleanly to Tick() once the new world's AudioDevice is ready.
            bPendingVoiceSpawn=true;
            PendingFadeSeconds=FadeSeconds;
        }
    }
    UE_LOG(LogTemp,Display,TEXT("Music: %s, %lld resident PCM bytes, repeat_after_gap=%d gap_samples=%d deferred=%d"),
        *Key,ResidentPcmBytes,Pcm->bRepeatAfterGap?1:0,Pcm->GapSamples,bPendingVoiceSpawn?1:0);
}
void UDragonMusic::Stop(float FadeSeconds)
{
    ++RequestGeneration;Requested.Empty();Current.Empty();LastError.Empty();bLoading=false;bPendingVoiceSpawn=false;PendingFadeSeconds=0.f;ResidentPcmBytes=0;
    if(Voice){Voice->FadeOut(FadeSeconds,0);FadingVoices.Add(Voice);}Voice=nullptr;Wave=nullptr;
}
bool UDragonMusic::Tick(float)
{
    const bool bNeedsVoice=!bMutedDevice && Wave && !bLoading &&
        (bPendingVoiceSpawn || (Wave->bLooping && (!IsValid(Voice) || !Voice->IsPlaying())));
    if(bNeedsVoice)
    {
        if(UWorld* World=GetReadyAudioWorld())
        {
            SpawnVoiceInWorld(World,bPendingVoiceSpawn?PendingFadeSeconds:0.25f);
        }
    }
    if(IsValid(Voice))Voice->SetVolumeMultiplier(EffectiveVolume());
    for(int32 I=FadingVoices.Num()-1;I>=0;--I)
        if(!IsValid(FadingVoices[I]) || !FadingVoices[I]->IsPlaying())
        {if(IsValid(FadingVoices[I]))FadingVoices[I]->DestroyComponent();FadingVoices.RemoveAt(I);}
    return true;
}
TSharedRef<FJsonObject> UDragonMusic::Diagnostics()const
{
    auto O=MakeShared<FJsonObject>();O->SetStringField(TEXT("requested"),Requested);O->SetStringField(TEXT("current"),Current);
    O->SetBoolField(TEXT("loading"),bLoading);O->SetBoolField(TEXT("playing"),IsValid(Voice)&&Voice->IsPlaying());
    O->SetBoolField(TEXT("pending_spawn"),bPendingVoiceSpawn);
    O->SetBoolField(TEXT("no_sound"),bMutedDevice);O->SetStringField(TEXT("error"),LastError);
    O->SetNumberField(TEXT("commit_count"),double(CommitCount));O->SetNumberField(TEXT("voice_spawn_count"),double(VoiceSpawnCount));
    O->SetNumberField(TEXT("voice_component_id"),IsValid(Voice)?double(Voice->GetAudioComponentID()):0.0);
    O->SetNumberField(TEXT("resident_pcm_bytes"),double(ResidentPcmBytes));O->SetNumberField(TEXT("fading_voices"),FadingVoices.Num());return O;
}

#if WITH_DEV_AUTOMATION_TESTS
void UDragonMusic::TestCommitSync(const FString& Key,TSharedPtr<const FDragonMusicPcm,ESPMode::ThreadSafe> Pcm,float FadeSeconds)
{
    Requested=Key;
    LastError.Empty();
    bLoading=true;
    bPendingVoiceSpawn=false;
    PendingFadeSeconds=0.f;
    const int32 Gen=++RequestGeneration;
    Commit(Key,Gen,MoveTemp(Pcm),FString(),FadeSeconds);
}
uint64 UDragonMusic::TestVoiceComponentId()const
{
    return IsValid(Voice)?Voice->GetAudioComponentID():0;
}
#endif
