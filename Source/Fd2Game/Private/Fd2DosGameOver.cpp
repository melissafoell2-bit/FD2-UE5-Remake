#include "Fd2DosGameOver.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
constexpr double BiosSeconds=65536./1193182.;
constexpr double PaletteHoldSeconds=.002;
uint16 Read16(const TArray<uint8>& Bytes,int32 Offset)
{return static_cast<uint16>(Bytes[Offset]|static_cast<uint16>(Bytes[Offset+1])<<8);}
uint32 Read32(const TArray<uint8>& Bytes,int32 Offset)
{return static_cast<uint32>(Read16(Bytes,Offset))|static_cast<uint32>(Read16(Bytes,Offset+2))<<16;}
int64 BiosTick(double Seconds)
{return FMath::FloorToInt64(Seconds/BiosSeconds+1.e-9);}
uint32 SignedBiosSnapshot(double Seconds)
{return static_cast<uint32>(static_cast<int32>(static_cast<int16>(BiosTick(Seconds)&65535)));}
}

bool FFd2DosGameOver::LoadParts(FFd2DosAssets& Assets,FString& Error)
{
    const TSharedPtr<FJsonObject>* Chunks=nullptr;const TArray<TSharedPtr<FJsonValue>>* Archive=nullptr;
    if(!Assets.Data() || !Assets.Data()->TryGetObjectField(TEXT("source_chunks"),Chunks) ||
       !(*Chunks)->TryGetArrayField(TEXT("fdother"),Archive) || !Archive->IsValidIndex(79))
    {Error=TEXT("Original205A4 FDOTHER79 metadata is absent");return false;}
    const auto Entry=(*Archive)[79]->AsObject();FString Path;double Id=0.,Length=0.;
    if(!Entry || !Entry->TryGetNumberField(TEXT("id"),Id) || Id!=79 ||
       !Entry->TryGetNumberField(TEXT("bytes"),Length) || Length<16 || Length>MAX_int32 ||
       !Entry->TryGetStringField(TEXT("path"),Path) || Path!=TEXT("source_chunks/fdother/079.bin"))
    {Error=TEXT("Original205A4 FDOTHER79 identity is invalid");return false;}
    TArray<uint8> Bytes;
    if(!FFileHelper::LoadFileToArray(Bytes,*(Assets.Root()/Path)) || Bytes.Num()!=static_cast<int32>(Length) || Read16(Bytes,0)!=2)
    {Error=TEXT("Original205A4 FDOTHER79 payload differs from its exact source table");return false;}
    for(int32 Part=0;Part<2;++Part)
    {
        const uint32 Offset=Read32(Bytes,8+Part*4);
        if(Offset>static_cast<uint32>(Bytes.Num()-13))
        {Error=TEXT("Original2C2E7 game-over frame header leaves FDOTHER79");return false;}
        Positions[Part]=FIntPoint(Read16(Bytes,Offset),Read16(Bytes,Offset+2));
        Parts[Part]=Assets.Image(FString::Printf(TEXT("ui/079/%03d"),Part));
        if(!Parts[Part] || Parts[Part]->Width!=Read16(Bytes,Offset+9) || Parts[Part]->Height!=Read16(Bytes,Offset+11))
        {Error=TEXT("Original2C2E7 game-over image dimensions differ from FDOTHER79");return false;}
    }
    BankBytes=Bytes.Num();PreparedArchive=MoveTemp(Bytes);return true;
}

void FFd2DosGameOver::Reset()
{
    Stage=EStage::Idle;Context=nullptr;BasePalette.Reset();Parts[0]=Parts[1]=nullptr;
    PreparedArchive.Empty();LocalArchive.Empty();BankBytes=0;Level=-1;Visible=false;Clock=NextBoundary=0.;LoadedAt=FreedAt=-1.;Pc=0;
    Host={};
    // The observer is a non-owning host dependency; restarting the same
    // presenter must not silently disconnect the host or native recorder.
}

bool FFd2DosGameOver::Begin(fd2::Game& Game,fd2::SourceRuntimeContext& Source,FFd2DosAssets& Assets,
                           const FFd2IndexedCanvas& CurrentScreen,const TArray<FColor>& SourceBasePalette,
                           double SourceStartSeconds,FFd2GameOverHost InHost,FString& Error)
{
    if(Active()){Error=TEXT("Original205A4 is already active");return false;}
    if(!InHost.RequestMusic){Error=TEXT("Original205B3 requires the shared source music owner");return false;}
    uint32 Outcome=0;
    if(!Source.ReadGlobal(0x3ecc,4,Outcome).ok || Outcome!=1 || Game.State().outcome!=fd2::BattleOutcome::Defeat ||
       Game.State().pending.Active() || Source.State().active || Source.State().pendingGateCaller)
    {Error=TEXT("Original2351D game-over entry requires completed source defeat caller");return false;}
    if(!FMath::IsFinite(SourceStartSeconds) || SourceStartSeconds<0. || SourceBasePalette.Num()!=256)
    {Error=TEXT("Original205A4 requires source time and the live3A65 base palette");return false;}
    for(const FColor& Color:SourceBasePalette)
        if((Color.R&3) || (Color.G&3) || (Color.B&3))
        {Error=TEXT("OriginalF488 base palette is not promoted source DAC6");return false;}
    Reset();
    // Decode/cache availability is checked before the first semantic write.
    // The original local E902 allocation is acquired only after fade-out.
    if(!LoadParts(Assets,Error))return false;
    Context=&Source;Host=MoveTemp(InHost);Frame=CurrentScreen;BasePalette=SourceBasePalette;Clock=SourceStartSeconds;Visible=true;
    if(!Write(0x1aac,1,0,Error))return false;
    Pc=0x205b3;if(!Host.RequestMusic(-1,1,Clock,Error))return false;
    return WaitBios(1,EStage::WaitBeforeFade,0x205bd,Error);
}

bool FFd2DosGameOver::Write(uint32 Address,unsigned Width,uint32 Value,FString& Error)
{
    const auto Result=Context->BindGlobal(Address,Width,Value);
    if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    return true;
}

bool FFd2DosGameOver::WaitBios(int32 Ticks,EStage Waiting,uint32 SourcePc,FString& Error)
{
    //151F1 captures a signed16 BIOS value, then waits for the unsigned
    // modular difference. Its deadline is the next absolute tick boundary.
    if(!Write(0x3a2c,4,SignedBiosSnapshot(Clock),Error))return false;
    Stage=Waiting;Pc=SourcePc;NextBoundary=(BiosTick(Clock)+Ticks)*BiosSeconds;return true;
}

void FFd2DosGameOver::Observe(EFd2GameOverWrite Kind)
{if(FrameObserver)FrameObserver(Kind,Clock,Frame);}

void FFd2DosGameOver::WritePalette(int32 Subtract)
{
    Level=Subtract;TArray<FColor> Colors;Colors.Reserve(256);
    for(const FColor& Base:BasePalette)
        Colors.Emplace(FMath::Max(0,(Base.R>>2)-Subtract)<<2,FMath::Max(0,(Base.G>>2)-Subtract)<<2,
                       FMath::Max(0,(Base.B>>2)-Subtract)<<2,255);
    Frame.SetPalette(Colors);Pc=0xf488;Observe(EFd2GameOverWrite::Palette);NextBoundary=Clock+PaletteHoldSeconds;
}

bool FFd2DosGameOver::CompleteBoundary(FString& Error)
{
    switch(Stage)
    {
    case EStage::WaitBeforeFade:
        if(!Write(0x3a2c,4,SignedBiosSnapshot(Clock),Error))return false;
        Stage=EStage::FadeOut;WritePalette(0);break;
    case EStage::FadeOut:
        if(Level<63){WritePalette(Level+1);break;}
        if(!Write(0x3bff,4,BankBytes,Error))return false;
        LocalArchive=MoveTemp(PreparedArchive);LoadedAt=Clock;Pc=0x205e9;
        // The original35058 writes every VGA byte. Pixel records those writes
        // when the incoming canvas carries an optional provenance plane.
        for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Frame.Pixel(X,Y,0);
        Observe(EFd2GameOverWrite::Clear);
        Frame.BlitLinear(*Parts[0],Positions[0].Y*320+Positions[0].X,320,-1);Pc=0x20605;
        Observe(EFd2GameOverWrite::Image0);Stage=EStage::FadeIn;WritePalette(64);break;
    case EStage::FadeIn:
        if(Level>0){WritePalette(Level-1);break;}
        return WaitBios(9,EStage::WaitFirst,0x2060f,Error);
    case EStage::WaitFirst:
        if(!Write(0x3a2c,4,SignedBiosSnapshot(Clock),Error))return false;
        Frame.BlitLinear(*Parts[1],Positions[1].Y*320+Positions[1].X,320,-1);Pc=0x2062b;
        Observe(EFd2GameOverWrite::Image1);return WaitBios(36,EStage::WaitSecond,0x20630,Error);
    case EStage::WaitSecond:
        if(!Write(0x3a2c,4,SignedBiosSnapshot(Clock),Error))return false;
        LocalArchive.Empty();FreedAt=Clock; //20639 ->135DC ->34EB6, original local79 freed
        if(!Write(0x1aac,1,1,Error) || !Write(0x3ecc,4,0,Error))return false;
        //23532/23539 finish the defeat caller, then234FD requests track18.
        // Prewriting1A11=18 would suppress its actual load at230D1.
        Pc=0x234fd;if(!Host.RequestMusic(18,0,Clock,Error))return false;
        Pc=0x1cfdc;Stage=EStage::Finished;break;
    default:Error=TEXT("Original205A4 reached an invalid continuation");return false;
    }
    return true;
}

bool FFd2DosGameOver::Advance(double DeltaSeconds,FString& Error)
{
    if(!FMath::IsFinite(DeltaSeconds) || DeltaSeconds<0.){Error=TEXT("Invalid original205A4 time delta");return false;}
    if(!Active())return true;
    const double End=Clock+DeltaSeconds;
    while(Active() && NextBoundary<=End+1.e-10)
    {
        Clock=NextBoundary;
        if(!CompleteBoundary(Error))return false;
    }
    if(Active())Clock=End;
    return true;
}

void FFd2DosGameOver::Render(FFd2IndexedCanvas& Out) const
{if(Visible)Out=Frame;}

FString FFd2DosGameOver::StateJson() const
{
    const auto Json=MakeShared<FJsonObject>();Json->SetBoolField(TEXT("active"),Active());Json->SetBoolField(TEXT("finished"),Finished());
    Json->SetNumberField(TEXT("source_pc"),Pc);Json->SetNumberField(TEXT("source_seconds"),Clock);
    Json->SetNumberField(TEXT("palette_level"),Level);Json->SetBoolField(TEXT("archive79_alive"),ArchiveAlive());
    Json->SetNumberField(TEXT("archive_loaded_at"),LoadedAt);Json->SetNumberField(TEXT("archive_freed_at"),FreedAt);
    Json->SetBoolField(TEXT("awaiting_key"),false);Json->SetNumberField(TEXT("title_entry_pc"),0x1cfdc);
    FString Text;FJsonSerializer::Serialize(Json,TJsonWriterFactory<>::Create(&Text));return Text;
}
