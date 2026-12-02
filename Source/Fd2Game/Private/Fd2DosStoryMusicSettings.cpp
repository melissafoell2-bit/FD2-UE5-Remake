#include "Fd2DosStory.h"

bool FFd2DosStory::SetSourceMusicEnabled(bool Enabled,FString& Error)
{
    if(!Database || !Core){Error=TEXT("Music setting has no initialized source context");return false;}
    //Initial configuration precedes1CFDC and campaign binding. It changes
    //the byte only; the actual149D4 menu arm owns its separate3886C call.
    const auto Result=Context.BindGlobal(0x1e61,1,Enabled?1:0);
    if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    Error.Reset();return true;
}

bool FFd2DosStory::ApplySourceMusicMenuSetting(bool Enabled,FString& Error)
{
    //149D4 has no3EF0 guard:14AB6 changes1E61, then14ACE calls3886C.
    //Only a current shared source heap owns the physical sequence history.
    if(!SetSourceMusicEnabled(Enabled,Error))return false;
    if(!HasSourceHeap())return true;
    uint32 Sequence=0;const auto Read=Context.ReadGlobal(0x3ed0,4,Sequence);
    if(!Read.ok){Error=UTF8_TO_TCHAR(Read.message.c_str());return false;}
    return CallSourceMusicLibrary(0x3886c,{Sequence,Enabled?127u:0u,1000u},Error);
}
