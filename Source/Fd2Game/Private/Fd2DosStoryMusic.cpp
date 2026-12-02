#include "Fd2DosStory.h"

bool FFd2DosStory::RequestSourceMusic(int32 Track,int32 LoopCount,FString& Error,double SourceSeconds)
{
    Error.Reset();
    if(!Database || !Core){Error=TEXT("Source music caller has not been initialized");return false;}
    if(!FMath::IsFinite(SourceSeconds) || SourceSeconds< -1.)
    {Error=TEXT("Source music caller time is invalid");return false;}
    const bool Shared=HasSourceHeap();
    // Older checkpoints have no physical heap or MDI initialization history.
    // Keep their presentation route; only a shared source profile can claim
    // the E902/stdio/allocation side effects below. No old heap is invented.
    const auto Read=[&](uint32 Address,unsigned Width,uint32 Legacy,uint32& Value)
    {
        const auto Result=Context.ReadGlobal(Address,Width,Value);
        if(Result.ok)return true;
        if(!Shared){Value=Legacy;return true;}
        Error=FString::Printf(TEXT("Source music global%04x/%u is unbound"),Address,Width);return false;
    };
    uint32 PreviousTrack=0;
    //230CA zero-extends the byte before comparing against the full argument.
    // In particular, previous255 never suppresses a request for signed-1.
    const auto Previous=Context.ReadGlobal(0x1a11,1,PreviousTrack);
    if(Previous.ok && PreviousTrack==static_cast<uint32>(Track))return true;
    if(!Previous.ok && Shared)
    {Error=TEXT("Source music global1A11/1 is unbound");return false;}
    const auto Wrote=Context.BindGlobal(0x1a11,1,static_cast<uint8>(Track));
    if(!Wrote.ok){Error=UTF8_TO_TCHAR(Wrote.message.c_str());return false;}
    const auto Present=[&](int32 Milliseconds,int32 TargetVolume)
    {
        View.MusicSpan=Track;View.MusicLoopCount=LoopCount;
        View.MusicFadeMilliseconds=Milliseconds;View.MusicTargetVolume=TargetVolume;
        View.MusicSourceSeconds=SourceSeconds>=0.?SourceSeconds:SourceExecutionSeconds;
        ++View.MusicRevision;
    };
    uint32 Sequence=0;
    if(Track==-1)
    {
        //230F8 only ramps the current sequence to0; it never releases3EE0.
        if(!Read(0x3ed0,4,0,Sequence))return false;
        if(Shared && !CallSourceMusicLibrary(0x3886c,{Sequence,0,4000},Error))return false;
        Present(4000,0);return true;
    }
    uint32 Driver=0;
    if(!Read(0x3ef0,1,1,Driver))return false;
    if(!Driver)return true; //1A11 was still written before this branch.
    if(Shared)
    {
        uint32 OldResource=0,Resource=0;
        if(!Read(0x3ee0,4,0,OldResource) || !Read(0x3ed0,4,0,Sequence))return false;
        //230128 stops the live sequence before E902 can free its resource.
        if(OldResource && !CallSourceMusicLibrary(0x386a3,{Sequence},Error))return false;
        if(!LoadSourceResource(0x1a79,OldResource,Track,Resource,Error))return false;
        const auto Bound=Context.BindGlobal(0x3ee0,4,Resource);
        if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}
        //33DB4 only locks the admitted resource pages. The original
        //library now writes the same VM heap/DS/device buffer.
        if(!CallSourceMusicLibrary(0x3853d,{Sequence,Resource,0},Error) ||
           !CallSourceMusicLibrary(0x38636,{Sequence},Error))return false;
    }
    uint32 Enabled=0;if(!Read(0x1e61,1,1,Enabled))return false;
    const bool FadeIn=Enabled && Track!=16 && Track!=17;
    if(Shared)
    {
        if(FadeIn && !CallSourceMusicLibrary(0x3886c,{Sequence,0,0},Error))return false;
        if(!CallSourceMusicLibrary(0x3886c,{Sequence,Enabled?127u:0u,FadeIn?2000u:0u},Error) ||
           !CallSourceMusicLibrary(0x388ee,{Sequence,static_cast<uint32>(LoopCount)},Error))return false;
    }
    Present(FadeIn?2000:0,Enabled?127:0);
    return true;
}
