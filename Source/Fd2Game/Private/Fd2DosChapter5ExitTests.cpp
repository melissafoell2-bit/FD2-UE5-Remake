#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "HAL/FileManager.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosField.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosTown.h"
#include "InputCoreTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalChapter5ExitTest,"Fd2.Dos.OriginalChapter5Exit",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalChapter5ExitTest::RunTest(const FString&)
{
    // Only the starting records are natural. The boss-death and all-enemy-dead
    // inputs below are declared component boundaries, not a battle playthrough.
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-chapter5-exit45");
    FString Text,Error;TSharedPtr<FJsonObject> Save,Original;
    const auto Json=[&](const TCHAR* Name,TSharedPtr<FJsonObject>& Out){return FFileHelper::LoadFileToString(Text,*(Root/Name))&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Out);};
    if(!Json(TEXT("natural-T10.fd2"),Save)||!Json(TEXT("source-exit.json"),Original)){AddError(TEXT("Missing bound original chapter5 exit component input"));return false;}
    FFd2DosAssets Assets;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;FFd2DosField Field;FFd2IndexedCanvas Live;
    const auto Ok=[&](const fd2::CommandResult& R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    TArray<uint8> CoreBytes;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !FBase64::Decode(Save->GetStringField(TEXT("core")),CoreBytes)||!Ok(Game.LoadDatabase(Data))||
       !Ok(Game.Deserialize(std::string(reinterpret_cast<const char*>(CoreBytes.GetData()),CoreBytes.Num())))||
       !Story.Initialize(Assets.Data(),Game,Error)||!Story.RestoreRuntimeState(Save->GetStringField(TEXT("source_context")),Save->GetStringField(TEXT("source_vm")),Error))
    {AddError(Error);return false;}
    if(!TestEqual(TEXT("actual natural starting chapter"),Game.State().chapter.value,5)||
       !TestEqual(TEXT("actual natural starting turn"),Game.State().turn,10)||
       !TestEqual(TEXT("actual natural starting RNG"),int32(Game.State().rng),53427)||
       !TestEqual(TEXT("actual persistent party has not yet recruited Marie"),int32(Game.State().party.size()),7))return false;
    auto* Source=Story.SourceRuntime();if(!Source){AddError(TEXT("Natural source owner absent"));return false;}
    Field.Initialize(Assets.Data());Field.SetSourceState(&Source->State());Field.SetSourceContext(Source);
    Field.SetSourceMemoryReader([&](uint32 A,unsigned W,uint32& V,FString& Why){return Story.ReadSourceMemory(A,W,V,Why);});
    Field.SetIconResourceResolver([&](int32 S){return Story.SourceFieldIconResource(S);});
    Field.SetIconFrameResolver([&](int32 S,int32 D,int32 F){return Story.SourceFieldIconFrame(S,D,F);});
    if(Story.HasSourceHeap())
    {
        FFd2SourceBackgroundHost B;
        B.ReadMasked=[&](uint32 G,int64 O,int32 N,TArray<uint8>& V,TArray<uint8>& K,FString& Why){return Story.ReadSourceBackground(G,O,N,V,K,Why);};
        B.CopyWords=[&](uint32 S,int64 SO,uint32 D,int64 DO,int32 N,FString& Why){return Story.CopySourceBackgroundWords(S,SO,D,DO,N,Why);};
        B.Rotate=[&](FString& Why){return Story.RotateSourceBackground(Why);};Field.SetSourceBackgroundHost(MoveTemp(B));
    }
    if(const auto* P=Assets.Palette(TEXT("master")))Live.SetPalette(*P);
    if(!Story.ReadSourceFieldViewport(Live,0,192,Error,true)){AddError(Error);return false;}
    double Seconds=2000.013;int32 Draws=0,Copies=0,ReloadDraws=0;bool DrawValid=true,NextIntro=false;
    Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Out){Out=Live;},
        [&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double At,int32 Rows,bool Cycle,FString& Why){
            const auto& V=Story.Presentation();const FIntPoint Camera=V.CameraCell*24;
            uint32 Algorithm=0,Mode=0,Cols=0,VisibleRows=0;
            if(!Story.ReadSourceMemory(0x3c03,4,Algorithm,Why)||!Story.ReadSourceMemory(0x1a83,4,Mode,Why)||
               !Story.ReadSourceMemory(0x1a87,4,Cols,Why)||!Story.ReadSourceMemory(0x1a8b,4,VisibleRows,Why))return false;
            if(NextIntro&&V.Primitive==0x1dd22)
            {
                if(Algorithm!=5||Mode!=0||Rows!=192||Cycle||Part!=EFd2FieldEffectDrawPart::Full||V.DialogVisible||V.TextPrinting)
                {Why=TEXT("Original1DD9F first field copy must precede fade/text with mode0 and F3F4(1)");return false;}++ReloadDraws;
            }
            Field.SetBackgroundResource(V.BackgroundResourceMap,V.BackgroundRevision);Field.SetBackgroundAlgorithmMap(Algorithm);
            Field.SetHighlightCells({},false);Field.SetHighlightPhaseOverride(-1);
            FFd2SourceFieldCoordinates Coordinates;Coordinates.TileCamera=V.CameraCell;Coordinates.TileCount={13,Rows==193?9:8};
            if(Part==EFd2FieldEffectDrawPart::Full&&Cycle)Field.ApplyPaletteCycle(At,Out,true);
            if((Part==EFd2FieldEffectDrawPart::Full||Part==EFd2FieldEffectDrawPart::TerrainOnly)&&
               !Field.DrawBase(V.CurrentMap,Camera,At,Assets,Out,FIntPoint::ZeroValue,Rows,&Why,&Coordinates))return false;
            if(Part==EFd2FieldEffectDrawPart::Full&&!Field.DrawCursor(V.CameraCell,V.CursorCell,Mode,Assets,Out,Why))return false;
            if(Part!=EFd2FieldEffectDrawPart::TerrainOnly)
            {
                TArray<const FFd2DosStoryActor*> Actors;for(const auto& A:V.Actors)if(!A.Dead)Actors.Add(&A);
                Actors.Sort([](const FFd2DosStoryActor& A,const FFd2DosStoryActor& B){return A.RuntimeSlot<B.RuntimeSlot;});
                if(!Actors.IsEmpty())Field.AdvanceSpriteClock(At);
                for(const auto* A:Actors)
                {
                    if(A->Cell.X<V.CameraCell.X-1||A->Cell.X>V.CameraCell.X+int32(Cols)||A->Cell.Y<V.CameraCell.Y-1||A->Cell.Y>V.CameraCell.Y+int32(VisibleRows)+1)continue;
                    uint32 Flags=0,Paralyzed=0;const uint32 Base=fd2::SourceRuntimeContext::UnitBuffer+A->RuntimeSlot*80;
                    if(Source->ReadMemory(Base+5,1,Flags)!=fd2::VmMemoryResult::Handled||Source->ReadMemory(Base+0x26,1,Paralyzed)!=fd2::VmMemoryResult::Handled)
                    {Why=TEXT("Declared exit actor has an unbound actual flag/pose consumer");return false;}
                    const auto* Im=Assets.Image(FString::Printf(TEXT("icons/%04d"),Story.SourceFieldIconFrame(A->RuntimeSlot,A->Facing,Paralyzed?0:A->IconFrame)));
                    if(!Im){Why=TEXT("Declared exit actor lacks its actual source icon");return false;}
                    Out.Blit(*Im,4+A->Cell.X*24-Camera.X+(Paralyzed?Field.ParalyzeOffset():0),4+A->Cell.Y*24-Camera.Y-6,(Flags&0x80)!=0);
                }
                if(Part!=EFd2FieldEffectDrawPart::UnitsOnly&&!Field.DrawForeground(V.CurrentMap,Camera,At,Assets,Out,Rows,&Why))return false;
            }
            if(Part==EFd2FieldEffectDrawPart::Full)Field.DrawHud(V.CurrentMap,Camera,V.CursorCell,Game,Assets,Out,true);
            ++Draws;DrawValid&=Rows==192;return true;
        },[&](const FFd2IndexedCanvas& Out,int32){Live=Out;++Copies;});
    Story.SetExternalTextPaletteObserver([&](double At,TArray<FColor>& Palette){FFd2IndexedCanvas Frame;Frame.SetPalette(Palette);Field.ApplyPaletteCycle(At,Frame,true);Palette=Frame.PaletteColors();});
    Story.SyncFieldPresentation({Save->GetIntegerField(TEXT("camera_x"))/24,Save->GetIntegerField(TEXT("camera_y"))/24},
        {Save->GetIntegerField(TEXT("cursor_x")),Save->GetIntegerField(TEXT("cursor_y"))});
    Story.Advance(0.,Seconds);
    TArray<TSharedPtr<FJsonValue>> Stages;
    const auto Drain=[&](const TCHAR* Label,int32 ExpectedWaits=-1){
        int32 Waits=0;TSet<int32> Sites;
        for(int32 I=0;I<200000&&Story.Presentation().Active&&!Story.Presentation().Faulted;++I)
        {
            Sites.Add(Story.Presentation().SourcePc);
            Story.DrawSourceDialogue(Assets,Live);Story.DrawSourcePalette(Assets,Live);
            if(Story.Presentation().AwaitingConfirmation){++Waits;if(!Story.Confirm())break;}
            Seconds+=1./120.;Story.Advance(1./120.,Seconds);
        }
        if(Story.Presentation().Faulted){AddError(FString(Label)+TEXT(": ")+Story.Presentation().Error);return false;}
        if(!TestFalse(FString(Label)+TEXT(" original caller returned within bound"),Story.Presentation().Active))return false;
        if(ExpectedWaits>=0&&!TestEqual(FString(Label)+TEXT(" first-poll original confirmation count"),Waits,ExpectedWaits))return false;
        auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("stage"),Label);Row->SetNumberField(TEXT("waits"),Waits);
        Row->SetNumberField(TEXT("rng"),Game.State().rng);Row->SetNumberField(TEXT("field"),Source->State().field.value);
        Row->SetNumberField(TEXT("draws"),Draws);Row->SetNumberField(TEXT("copies"),Copies);
        TArray<TSharedPtr<FJsonValue>> SourceSites;for(int32 P:Sites)SourceSites.Add(MakeShared<FJsonValueNumber>(P));Row->SetArrayField(TEXT("observed_host_callsites"),SourceSites);Stages.Add(MakeShared<FJsonValueObject>(Row));return true;
    };
    const auto Write=[&](int32 Slot,uint32 At,unsigned Width,uint32 Value){return Source->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+At,Width,Value)==fd2::VmMemoryResult::Handled;};
    const auto DeclareDead=[&](int32 Slot){uint32 Flags=0;return Source->ReadMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+5,1,Flags)==fd2::VmMemoryResult::Handled&&Write(Slot,5,1,Flags|1)&&Write(Slot,0x40,2,0);};
    // Exact D19 source record: original chapter5 boss raw runtime12, type2/id19.
    if(!DeclareDead(12)||!Story.BeginEvent(19,0,Error)||!Drain(TEXT("D19"),2)){AddError(Error);return false;}
    if(!TestEqual(TEXT("independent original D19 RNG"),int32(Game.State().rng),Original->GetIntegerField(TEXT("d19_rng"))))return false;
    for(int32 I=7;I<=36;++I){uint32 AI=0;if(Source->ReadMemory(fd2::SourceRuntimeContext::UnitBuffer+I*80+0x34,1,AI)!=fd2::VmMemoryResult::Handled||!TestEqual(TEXT("31C3A only changes low AI bits"),AI&7u,7u))return false;}
    if(!Story.BeginGate(0,Error,true)||!Drain(TEXT("C4_after_D19"),0)||!Story.FinishCallerBoundary(Error)||
       !TestTrue(TEXT("boss death with live enemies stays in chapter5"),Game.State().outcome==fd2::BattleOutcome::Ongoing&&!Source->State().awaitingInterchapterMenu))return false;
    // Second declared component boundary: all remaining raw camp0 actors dead.
    for(const auto& U:Game.State().units)if(U.camp==fd2::Camp::Enemy&&!U.dead)if(!DeclareDead(U.slot.value))return false;
    if(!Story.BeginGate(0,Error,true)||!Drain(TEXT("C4_all_enemies_dead"),0)||!Story.FinishCallerBoundary(Error)||
       !Drain(TEXT("A4"),Original->GetIntegerField(TEXT("a4_waits")))){AddError(Error);return false;}
    if(!TestEqual(TEXT("independent original A4 RNG"),int32(Game.State().rng),Original->GetIntegerField(TEXT("a4_rng")))||
       !TestTrue(TEXT("A4 pauses before B5 at real interchapter owner"),Source->State().awaitingInterchapterMenu&&Story.Presentation().AwaitingInterchapterMenu&&Game.State().chapter.value==5))return false;
    const FString BytesHex=Original->GetStringField(TEXT("party_hex")),KnownHex=Original->GetStringField(TEXT("party_known_hex"));int32 Compared=0;
    if(!TestEqual(TEXT("original EC4E 8-record result"),BytesHex.Len(),8*80*2)||!TestEqual(TEXT("original party provenance length"),KnownHex.Len(),BytesHex.Len()))return false;
    for(int32 I=0;I<8*80;++I)if(FCString::Strtoui64(*KnownHex.Mid(I*2,2),nullptr,16))
    {
        uint32 V=0;const uint32 Expected=FCString::Strtoui64(*BytesHex.Mid(I*2,2),nullptr,16);
        if(Source->ReadMemory(fd2::SourceRuntimeContext::PartyBuffer+I,1,V)!=fd2::VmMemoryResult::Handled||V!=Expected)
        {AddError(FString::Printf(TEXT("Original E9ED/EC4E party byte0x%x differs: %u/%u"),I,V,Expected));return false;}++Compared;
    }
    FFd2TownCallbacks Callbacks;TArray<int32> Music;
    Callbacks.SourceSeconds=[&](){return Seconds;};
    Callbacks.ReadSourcePaletteBase=[&](TArray<FColor>& Out,FString& Why){return Story.SourceBasePalette(Out,Why);};
    Callbacks.WriteSourcePalette=[&](const TArray<FColor>& Colors){Live.SetPalette(Colors);};
    Callbacks.RequestMusic=[&](int32 Track,int32 Loops,double At,FString& Why){Music.Add(Track);return Story.RequestSourceMusic(Track,Loops,Why,At);};
    Callbacks.DrawTokens=[&](FFd2IndexedCanvas& Out,const TArray<int32>& Values,int32 X,int32 Y,int32 Width,uint8 Color,int32 Pitch,bool Shadow){
        const auto* Atlas=Assets.Image(TEXT("glyphs/atlas"));if(!Atlas)return;const int32 Left=X,Columns=Atlas->Width/16;
        for(int32 G:Values){if(G==65535)break;if(G==65534){X=Left;Y+=Pitch;continue;}if(G>=65530)continue;
            if(X+16>Left+Width){X=Left;Y+=Pitch;}const int32 SX=G%Columns*16,SY=G/Columns*16;if(G<0||SY+16>Atlas->Height)continue;
            if(Shadow)Out.Rect(X,Y,16,16,74,true);
            for(int32 Py=0;Py<16;++Py){for(int32 Px=0;Px<16;++Px){if(Atlas->Indices[(SY+Py)*Atlas->Width+SX+Px])
            {if(Shadow){Out.Pixel(X+Px-1,Y+Py+1,76);Out.Pixel(X+Px,Y+Py+1,76);}Out.Pixel(X+Px,Y+Py,Color);}}}
            X+=16;}
    };
    FFd2DosTown Town;if(!Town.Initialize(Assets,Game,Story,MoveTemp(Callbacks),Error)||!Town.Begin(Live,Error)){AddError(Error);return false;}
    Town.Render(Live);const auto TownState=Town.StateJson();
    if(!TestEqual(TEXT("Town uses the advanced original chapter index"),TownState->GetIntegerField(TEXT("source_chapter_index")),5)||
       !TestTrue(TEXT("chapter6 normal town requests source music10"),Music==TArray<int32>({10})))return false;
    // Normal town: original left,left chooses leave; Enter,Enter accepts513.
    for(const FKey Key:{EKeys::Left,EKeys::Left,EKeys::Enter,EKeys::Enter}){Town.HandleKey(Key);Town.Render(Live);}
    if(!Town.LastError().IsEmpty()){AddError(Town.LastError());return false;}
    FFd2TownRequest Request;int32 Continues=0;while(Town.DrainRequest(Request))
    {if(Request.Kind!=EFd2TownRequest::ContinueIntro){AddError(TEXT("Unexpected external request in normal8-member leave"));return false;}++Continues;}
    NextIntro=true;
    if(!TestEqual(TEXT("normal small party bypasses selection exactly once"),Continues,1)||
       !Story.ContinueAfterInterchapterMenu(Error)){AddError(Error);return false;}Town.Close();
    if(!TestEqual(TEXT("1DD22 copies new field before yielding its fade to B5"),ReloadDraws,1))return false;
    if(!Drain(TEXT("B5"))){return false;}
    uint32 Index=0,Allow=0;if(!Ok(Source->ReadGlobal(0x3c03,4,Index))||!Ok(Source->ReadGlobal(0x1aac,1,Allow)))return false;
    if(!TestTrue(TEXT("real B5 opens sixth playable field"),Game.State().chapter.value==6&&Game.State().map.value==5&&Source->State().field.value==5&&Index==5&&Allow==1&&Game.State().outcome==fd2::BattleOutcome::Ongoing)||
       !TestEqual(TEXT("Marie is an actual persistent deployed member"),Game.State().party.back().sourceIdentityByte8,uint8(10))||
       !TestTrue(TEXT("B5 final104C3 focuses actual Sol"),Story.Presentation().CursorCell==FIntPoint(Game.State().units[0].cell.x,Game.State().units[0].cell.y))||
       !TestTrue(TEXT("real source field/text surface consumers executed"),DrawValid&&Draws>0&&Copies>0))return false;
    FString ContextSave,VmSave;if(!Story.SaveRuntimeState(ContextSave,VmSave,Error)){AddError(Error);return false;}
    auto Report=MakeShared<FJsonObject>();Report->SetBoolField(TEXT("ok"),true);Report->SetArrayField(TEXT("stages"),Stages);Report->SetNumberField(TEXT("compared_original_party_bytes"),Compared);Report->SetNumberField(TEXT("original_1DD9F_copies_before_B5_text"),ReloadDraws);
    Report->SetStringField(TEXT("scope"),TEXT("ActualT10 records plus declared boss/all-enemy death component inputs; full production Story D19/C4/A4, public Town leave, B5; independent original D19/A4 waits/RNG/known party bytes. Not natural victory, shared-startup heap history, whole-screen DOS equality or human visual acceptance."));
    FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Text));const FString Output=FPaths::ProjectSavedDir()/TEXT("Checks");IFileManager::Get().MakeDirectory(*Output,true);
    return FFileHelper::SaveStringToFile(Text,*(Output/TEXT("chapter5-exit45-native.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
#endif
