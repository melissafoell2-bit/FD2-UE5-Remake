#include "Fd2DosTown.h"
#include "Fd2TownSourceClock.h"
#include "Fd2DosEasyItems.h"
#include "Fd2DosNumbers.h"
#include "Fd2DosStory.h"
#include "Dom/JsonValue.h"

namespace
{
TSharedPtr<FJsonObject> Obj(const TSharedPtr<FJsonObject>& O,const TCHAR* K)
{ const TSharedPtr<FJsonObject>* V=nullptr;return O&&O->TryGetObjectField(K,V)?*V:nullptr; }
const TArray<TSharedPtr<FJsonValue>>& Arr(const TSharedPtr<FJsonObject>& O,const TCHAR* K)
{ static const TArray<TSharedPtr<FJsonValue>> Empty;const TArray<TSharedPtr<FJsonValue>>* V=nullptr;return O&&O->TryGetArrayField(K,V)?*V:Empty; }
int32 Num(const TSharedPtr<FJsonObject>& O,const TCHAR* K,int32 D=0)
{ double V;return O&&O->TryGetNumberField(K,V)?static_cast<int32>(V):D; }
FString Str(const TSharedPtr<FJsonObject>& O,const TCHAR* K)
{ FString V;if(O)O->TryGetStringField(K,V);return V; }
FIntPoint Point(const TSharedPtr<FJsonObject>& O,const TCHAR* K,FIntPoint D=FIntPoint::ZeroValue)
{ const auto& A=Arr(O,K);return A.Num()>=2?FIntPoint(A[0]->AsNumber(),A[1]->AsNumber()):D; }
TSharedPtr<FJsonObject> Find(const TSharedPtr<FJsonObject>& O,const TCHAR* K,const TCHAR* Id,int32 Value)
{ for(const auto& V:Arr(O,K))if(Num(V->AsObject(),Id,-1)==Value)return V->AsObject();return nullptr; }
constexpr double BiosHz=1193182.0/65536.0;
bool Inside(FIntPoint P,FIntPoint O,FIntPoint Size)
{ return P.X>=O.X&&P.Y>=O.Y&&P.X<O.X+Size.X&&P.Y<O.Y+Size.Y; }
}

bool FFd2DosTown::Initialize(FFd2DosAssets& A,fd2::Game& G,FFd2DosStory& S,FFd2TownCallbacks C,FString& Error)
{
    Assets=&A;Game=&G;Story=&S;Callbacks=MoveTemp(C);Ui=Obj(A.Data(),TEXT("ui"));Town=Obj(Ui,TEXT("town"));
    if(!Town||!Obj(Ui,TEXT("interiors"))||!Callbacks.DrawTokens||!Callbacks.SourceSeconds||!Callbacks.RequestMusic)
    { Error=TEXT("Town requires source UI, glyph, clock and synchronous music owners.");return false; }
    S.BindExternalTextAssets(A);return true;
}
bool FFd2DosTown::Begin(const FFd2IndexedCanvas& Screen,FString& Error)
{
    if(!Assets||!Game||!Story||!Story->SourceRuntime()||!Story->SourceRuntime()->State().awaitingInterchapterMenu)
    { Error=TEXT("Town can only enter at the source A-to-B interchapter boundary.");return false; }
    if(!Story->EnterInterchapterSurface(Error))return false;
    // A has advanced DS:3C03 while Game.chapter still identifies the previous
    // battlefield. EC4E's persistent party must survive until the next B load.
    uint32 SourceChapter=0;
    const auto ChapterResult=Story->SourceRuntime()->ReadGlobal(0x3c03,4,SourceChapter);
    if(!ChapterResult){Error=UTF8_TO_TCHAR(ChapterResult.message.c_str());return false;}
    SourceChapterIndex=static_cast<int32>(SourceChapter);
    TArray<FColor> EntryPalette;
    if(!Callbacks.ReadSourcePaletteBase||!Callbacks.WriteSourcePalette)
    {Error=TEXT("Town entry requires the original source palette owners.");return false;}
    if(!Callbacks.ReadSourcePaletteBase(EntryPalette,Error))return false;
    if(EntryPalette.Num()!=256){Error=TEXT("Town entry requires all 256 source palette colors.");return false;}
    //23941: all interchapter entry paths leave field mode before the skip
    //branch. Individual exit/save callers temporarily set mode1 themselves.
    const auto TownMode=Story->SourceRuntime()->BindGlobal(0x3a51,4,0);
    if(!TownMode.ok){Error=UTF8_TO_TCHAR(TownMode.message.c_str());return false;}
    PromotionFlow=EPromotionFlow::None;PromotionConfirmationReady=false;bDeploymentCommitted=false;
    Previous=Screen;bActive=true;RevivalActive=CashActive=CashRevivalTransaction=PromotionActive=false;VisualRevision=0;Time=0.;ExitAt=-1.;Requests.Empty();ErrorText.Empty();TownOption=0;MenuIndex=0;Index=0;FirstVisible=0;
    Member=Recipient=InventorySlot=ItemId=-1;NameSid=SecondarySid=-1;NumberValue=0;Interior.Reset();
    Shop=Find(Assets->Data(),TEXT("shops"),TEXT("chapter"),SourceChapterIndex+1);
    Backdrop=Find(Town,TEXT("backgrounds"),TEXT("town_type"),Num(Shop,TEXT("town_type"),-1));
    const auto& Skip=Arr(Town,TEXT("skip_town_by_chapter_index"));
    bSkipTown=Skip.IsValidIndex(SourceChapterIndex)&&Skip[SourceChapterIndex]->AsNumber()!=0;bSavingBeforeIntro=false;Page=EPage::Outer;
    if(bSkipTown)Ask(EAction::SkipSave,Num(Town,TEXT("save_prompt_string_id")),EPage::Outer); //239B5 has no230BF call
    else if(!Shop||!Backdrop){Error=TEXT("The source chapter has no bound town backdrop.");bActive=false;return false;}
    else if(!RequestMusic(Num(Town,TEXT("music_span")),0)){Error=ErrorText;bActive=false;return false;}
    //2389A draws the town, then23B72 calls1CC6D: its final F488(0,255,0)
    //restores the source base DAC. The skip-town branch does the same at239E4.
    //Previous retains border pixels, not the prior outro's black DAC (A7:20CE1).
    //Keep this in the common entry owner for both natural arrival and Load.
    Previous.SetPalette(EntryPalette);Callbacks.WriteSourcePalette(EntryPalette);
    return true;
}
void FFd2DosTown::Close(){bDeploymentCommitted=false;PromotionFlow=EPromotionFlow::None;PromotionConfirmationReady=false;bActive=false;RevivalActive=CashActive=CashRevivalTransaction=PromotionActive=false;ExitAt=-1.;Requests.Empty();Page=EPage::Outer;}
void FFd2DosTown::Advance(double Seconds)
{
    if(!bActive||!ErrorText.IsEmpty())return;const double Delta=FMath::Max(0.,Seconds);AdvanceRevival(AdvanceCash(Delta));
    if(PromotionConfirmationReady)
    {
        Story->AdvanceExternalConfirmation(Delta,Callbacks.SourceSeconds());
        Story->DrawExternalText(*Assets,PromotionCanvas);++VisualRevision;
        if(Story->Presentation().Faulted){ErrorText=Story->Presentation().Error;PromotionFlow=EPromotionFlow::Fault;}
    }
    else if(PromotionFlow!=EPromotionFlow::None)AdvancePromotionFlow(Delta);else AdvancePromotion(Delta);
    Time+=Delta;
    if(ExitAt>=0.&&Time>=ExitAt){ExitAt=-1.;Queue(EFd2TownRequest::ExitGame);Page=EPage::External;}
}

bool FFd2DosTown::ResolvePromotionTarget(int32 PartyIdx,fd2::ResourceIndex& OutTarget) const
{
    OutTarget={};
    const auto* Context=Story?Story->SourceRuntime():nullptr;
    const auto* Unit=PartyUnit(PartyIdx);
    if(!Context||!Unit||!Assets||!Assets->Data())return false;
    // Original FD2.EXE 0x28556 excludes Lancelot (form 7, job 11 Paladin) but
    // omitted Kailas (form 16, job 15 Dragon Swordsman), who joins already
    // promoted to a 2nd-tier class. All promotable 1st-tier jobs are strictly
    // 1..8, and valid promotion targets must have FIGANI standing animations
    // (old_form*3 and target_form*3) so 0x2D274 never faults on unused form 48.
    if(Unit->form.value==16||Unit->job<1||Unit->job>8)return false;
    if(!Context->PartyPromotionTarget(fd2::PartyIndex(PartyIdx),OutTarget))return false;
    const auto OldAnim=Find(Assets->Data(),TEXT("animations"),TEXT("id"),Unit->form.value*3);
    const auto NewAnim=Find(Assets->Data(),TEXT("animations"),TEXT("id"),OutTarget.value*3);
    if(!OldAnim||Arr(OldAnim,TEXT("frames")).IsEmpty()||!NewAnim||Arr(NewAnim,TEXT("frames")).IsEmpty())
    {OutTarget={};return false;}
    return true;
}

bool FFd2DosTown::PreparePromotionVisual(int32 OldForm,int32 NewForm,TArray<FColor>& Base,TArray<FColor>& Current)
{
    PromotionVisual=Obj(Obj(Interior,TEXT("promotion")),TEXT("visual"));
    PromotionOldAnimation=Find(Assets->Data(),TEXT("animations"),TEXT("id"),OldForm*3);
    PromotionNewAnimation=Find(Assets->Data(),TEXT("animations"),TEXT("id"),NewForm*3);
    if(!PromotionVisual||!PromotionOldAnimation||!PromotionNewAnimation||
       !Callbacks.ReadSourcePaletteBase||!Callbacks.ReadCurrentPalette||!Callbacks.WriteSourcePalette||!Callbacks.SourceSeconds)
    {ErrorText=TEXT("Original promotion requires both FIGANI standing groups, source backgrounds and palette/time owners.");return false;}
    for(int32 I=0;I<3;++I)if(!Assets->Image(FString::Printf(TEXT("backgrounds/%d"),I)))
    {ErrorText=TEXT("Original promotion BG.DAT sequence is unavailable.");return false;}
    for(const auto& Animation:{PromotionOldAnimation,PromotionNewAnimation})
    {
        if(Arr(Animation,TEXT("frames")).IsEmpty()){ErrorText=TEXT("Original promotion standing group is empty.");return false;}
        for(const auto& Value:Arr(Animation,TEXT("frames")))if(!Assets->Image(Str(Value->AsObject(),TEXT("image_key"))))
        {ErrorText=TEXT("Original promotion standing frame is unavailable.");return false;}
    }
    if(!Callbacks.ReadSourcePaletteBase(Base,ErrorText))return false;Callbacks.ReadCurrentPalette(Current);
    if(Base.Num()!=256||Current.Num()!=256){ErrorText=TEXT("Promotion needs all 256 source and current DAC colors.");return false;}
    return true;
}
void FFd2DosTown::PromotionWaitBios(int32 Ticks)
{
    const double Now=PromotionStarted+PromotionElapsed;
    const int64 Tick=static_cast<int64>(FMath::FloorToDouble(Now*BiosHz+1e-9));
    PromotionRemaining=FMath::Max(0.,static_cast<double>(Tick+Ticks)/BiosHz-Now);
}
void FFd2DosTown::WritePromotionPalette(int32 Level,bool Add,double Wait)
{
    TArray<FColor> Colors=PromotionBasePalette;
    for(auto& C:Colors)
    {
        C.R=FMath::Clamp((C.R>>2)+(Add?Level:-Level),0,63)<<2;
        C.G=FMath::Clamp((C.G>>2)+(Add?Level:-Level),0,63)<<2;
        C.B=FMath::Clamp((C.B>>2)+(Add?Level:-Level),0,63)<<2;
    }
    PromotionCanvas.SetPalette(Colors);Callbacks.WriteSourcePalette(Colors);
    ++PromotionPaletteWrites;++VisualRevision;PromotionRemaining=Wait;
}
void FFd2DosTown::DrawPromotionScene(bool NewForm,int32 Background,int32 Frame,int32 Offset)
{
    PromotionCanvas.Clear(0);PromotionBackground=Background;
    PromotionCanvas.BlitLinear(*Assets->Image(FString::Printf(TEXT("backgrounds/%d"),Background)),50*640,640);
    const auto F=Arr(NewForm?PromotionNewAnimation:PromotionOldAnimation,TEXT("frames"))[Frame]->AsObject();
    PromotionCanvas.BlitLinear(*Assets->Image(Str(F,TEXT("image_key"))),Num(F,TEXT("x"))+Offset+Num(F,TEXT("y"))*640,640);
    ++PromotionDrawCount;++VisualRevision;
}
void FFd2DosTown::DrawPromotionIdle(bool NewForm)
{
    //2D55C resets background phase for each old/new call. Frame latency uses
    //the original equality comparison; latency0 never advances its frame.
    PromotionBackground=(PromotionBackground+1)%3;
    DrawPromotionScene(NewForm,PromotionBackground,PromotionFrame);
    const auto& Frames=Arr(NewForm?PromotionNewAnimation:PromotionOldAnimation,TEXT("frames"));
    if(++PromotionLatency==Num(Frames[PromotionFrame]->AsObject(),TEXT("latency")))
    {PromotionLatency=0;if(++PromotionFrame==Frames.Num())PromotionFrame=0;}
    PromotionWaitBios(1);
}
void FFd2DosTown::StartPromotionVisual(const FFd2IndexedCanvas& Screen,const TArray<FColor>& Base,double SourceTime)
{
    PromotionCanvas=PromotionPrevious=Screen;PromotionBasePalette=Base;PromotionStarted=SourceTime;
    PromotionElapsed=0.;PromotionIndex=PromotionFrame=PromotionLatency=PromotionBackground=0;
    PromotionDrawCount=PromotionPaletteWrites=0;PromotionActive=true;PromotionStage=EPromotionStage::InitialFade;Page=EPage::PromotionPresentation;
    WritePromotionPalette(0,false,.002);
}
void FFd2DosTown::StepPromotion()
{
    switch(PromotionStage)
    {
    case EPromotionStage::InitialFade:
        if(++PromotionIndex<64){WritePromotionPalette(PromotionIndex,false,.002);return;}
        PromotionStage=EPromotionStage::InitialWait;PromotionWaitBios(1);return;
    case EPromotionStage::InitialWait:
        //2D379..2D418 have no explicit wait: nine copies and F488 writes.
        for(int32 I=8,Bg=0;I>=0;--I){Bg=(Bg+1)%3;DrawPromotionScene(false,Bg,0,I*10);WritePromotionPalette(I*6,false,0.);}
        PromotionStage=EPromotionStage::OldIdle;PromotionIndex=PromotionFrame=PromotionLatency=PromotionBackground=0;DrawPromotionIdle(false);return;
    case EPromotionStage::OldIdle:
        if(++PromotionIndex<16){DrawPromotionIdle(false);return;}
        PromotionStage=EPromotionStage::WhiteFade;PromotionIndex=0;WritePromotionPalette(0,true,.01);return;
    case EPromotionStage::WhiteFade:
        if(++PromotionIndex<20){WritePromotionPalette(PromotionIndex*3,true,.01);return;}
        DrawPromotionScene(true,0,0,200);WritePromotionPalette(0,false,0.);
        PromotionStage=EPromotionStage::NewIdle;PromotionIndex=PromotionFrame=PromotionLatency=PromotionBackground=0;DrawPromotionIdle(true);return;
    case EPromotionStage::NewIdle:
        if(++PromotionIndex<24){DrawPromotionIdle(true);return;}
        PromotionStage=EPromotionStage::FinalFade;PromotionIndex=0;WritePromotionPalette(0,false,.002);return;
    case EPromotionStage::FinalFade:
        if(++PromotionIndex<64){WritePromotionPalette(PromotionIndex,false,.002);return;}
        //2D4F1 restores the saved church indices while the DAC is black.
        PromotionCanvas=PromotionPrevious;PromotionStage=EPromotionStage::Restore;PromotionIndex=64;WritePromotionPalette(64,false,.002);return;
    case EPromotionStage::Restore:
        if(--PromotionIndex>=0){WritePromotionPalette(PromotionIndex,false,.002);return;}
        PromotionActive=false;++VisualRevision;return;
    }
}
double FFd2DosTown::AdvancePromotion(double Seconds)
{
    while(PromotionActive)
    {
        if(Seconds+1e-12<PromotionRemaining){PromotionElapsed+=Seconds;PromotionRemaining-=Seconds;return 0.;}
        PromotionElapsed+=PromotionRemaining;Seconds=FMath::Max(0.,Seconds-PromotionRemaining);PromotionRemaining=0.;StepPromotion();
    }
    return Seconds;
}

bool FFd2DosTown::PromotionResult(const fd2::CommandResult& Result)
{
    if(Result)return true;
    ErrorText=UTF8_TO_TCHAR(Result.message.c_str());PromotionFlow=EPromotionFlow::Fault;return false;
}
bool FFd2DosTown::PromotionPortrait(int32 Form,double SourceTime)
{
    PromotionCursorSeconds=SourceTime;PromotionTextHistory.Empty();
    if(Form<0||!Story->SetExternalTextSourceSeconds(SourceTime,ErrorText)||
       !Story->BeginExternalPortrait(Form,PromotionCanvas,ErrorText))
    {if(ErrorText.IsEmpty())ErrorText=TEXT("Original promotion portrait source is unavailable.");PromotionFlow=EPromotionFlow::Fault;return false;}
    Story->DrawExternalText(*Assets,PromotionCanvas);++VisualRevision;return true;
}
bool FFd2DosTown::PromotionText(int32 Sid,uint32 Destination,bool FlushKeys)
{
    if(!Story->Presentation().CurrentTextTokens.IsEmpty())PromotionTextHistory.Add(Story->Presentation().CurrentTextTokens);
    while(PromotionTextHistory.Num()>2)PromotionTextHistory.RemoveAt(0);
    FFd2DosExternalTextRequest Request;Request.Chunk=0;Request.Entry=Sid;Request.Destination=Destination;
    Request.FlushKeysBefore=FlushKeys;
    if(!Story->BeginExternalText(Request,PromotionCanvas,ErrorText)){PromotionFlow=EPromotionFlow::Fault;return false;}
    PromotionString=Sid;++PromotionTextCalls;Story->DrawExternalText(*Assets,PromotionCanvas);++VisualRevision;return true;
}
void FFd2DosTown::DrawPromotionDialogRestoreStep(const FFd2IndexedCanvas& Dialog,int32 Top)
{
    PromotionCanvas=PromotionReturnCanvas;PromotionCanvas.SetPalette(Dialog.PaletteColors());
    const int32 Height=FMath::Min(86,200-Top);
    for(int32 Y=0;Y<Height;++Y)for(int32 X=5;X<315;++X)
        PromotionCanvas.Pixel(X,Top+Y,Dialog.Pixels()[(112+Y)*320+X]);
    ++PromotionRestoreCopies;++VisualRevision;
}
void FFd2DosTown::RestorePromotionDialog()
{
    //240DE ->16E94: five untimed downward copies, then the saved full screen.
    //Keep their actual rasters in source order without adding presentation waits.
    const auto Dialog=PromotionCanvas;const auto Colors=Dialog.PaletteColors();
    for(int32 I=1;I<6;++I)
    {
        DrawPromotionDialogRestoreStep(Dialog,112+I*13);
    }
    PromotionCanvas=PromotionReturnCanvas;PromotionCanvas.SetPalette(Colors);++VisualRevision;
}
void FFd2DosTown::OpenPromotionSelection(double SourceTime)
{
    const auto Promotion=Obj(Interior,TEXT("promotion"));auto* Context=Story->SourceRuntime();
    if(!Context||!Promotion||!Callbacks.SourceSeconds||!Callbacks.ReadCurrentPalette)
    {ErrorText=TEXT("Original promotion needs its persistent party and source text clock.");return;}
    Action=EAction::Promote;Choices.Empty();Index=FirstVisible=0;PromotionConfirmationReady=false;
    for(int32 I=0;I<static_cast<int32>(Game->State().party.size());++I)
    {fd2::ResourceIndex Target;if(ResolvePromotionTarget(I,Target))Choices.Add(I);}
    TArray<FColor> Colors;if(SourceTime<0.){Callbacks.ReadCurrentPalette(Colors);SourceTime=Callbacks.SourceSeconds();}else Colors=PromotionCanvas.PaletteColors();
    PromotionCanvas.SetPalette(Colors);DrawInterior(PromotionCanvas,false);PromotionReturnCanvas=PromotionCanvas;
    PromotionFlow=EPromotionFlow::GreetingText;Page=EPage::PromotionPresentation;
    if(!PromotionPortrait(Num(Promotion,TEXT("keeper_form"),-1),SourceTime))return;
    const int32 Sid=Num(Promotion,Choices.IsEmpty()?TEXT("empty_string_id"):TEXT("choose_string_id"));
    PromotionText(Sid,0xa94cc,false);
}
void FFd2DosTown::OpenPromotionConfirmation()
{
    const auto Promotion=Obj(Interior,TEXT("promotion"));const auto* Unit=PartyUnit(Member);
    if(!Unit||!Promotion)return;TArray<FColor> Colors;Callbacks.ReadCurrentPalette(Colors);
    //28230 has closed the candidate list before creating the keeper question.
    PromotionCanvas.SetPalette(Colors);DrawInterior(PromotionCanvas,false);PromotionReturnCanvas=PromotionCanvas;
    PromotionFlow=EPromotionFlow::ConfirmationText;Page=EPage::PromotionPresentation;
    if(!PromotionPortrait(Num(Promotion,TEXT("keeper_form"),-1),Callbacks.SourceSeconds()))return;
    if(!PromotionResult(Story->SourceRuntime()->BindGlobal(0x3ad9,4,Unit->form.value+1)))return;
    PromotionText(Num(Promotion,TEXT("confirm_string_id")),0xa94cc,false);
}
void FFd2DosTown::PrepareNextPromotionResult()
{
    auto* Context=Story->SourceRuntime();
    while(Context&&Context->State().pendingPartyPromotion)
    {
        const auto Stage=Context->State().pendingPartyPromotion->stage;
        if(Stage==fd2::SourcePromotionStage::GrowthReady)
        {
            if(!PromotionResult(Context->PreparePartyPromotionGrowth()))return;
            const auto Receipt=*Context->State().pendingPartyPromotion->receipt;
            if(!Receipt.gain){if(!PromotionResult(Context->CommitPartyPromotionGrowth()))return;continue;}
            if(Receipt.scroll)
            {
                if(!Story->ScrollExternalText(PromotionCanvas,ErrorText)){PromotionFlow=EPromotionFlow::Fault;return;}
                ++PromotionScrollCalls;++VisualRevision;
            }
            PromotionFlow=EPromotionFlow::GrowthText;
            PromotionText(Receipt.sid,0xa951f+Receipt.row*6080,true);return;
        }
        if(Stage==fd2::SourcePromotionStage::MoveReady)
        {
            if(!PromotionResult(Context->PreparePartyPromotionMove()))return;
            const auto Receipt=*Context->State().pendingPartyPromotion->receipt;
            if(!Receipt.gain){if(!PromotionResult(Context->CommitPartyPromotionMove()))return;continue;}
            PromotionFlow=EPromotionFlow::MoveText;
            PromotionText(Receipt.sid,0xa951f+Receipt.row*6080,false);return;
        }
        if(Stage==fd2::SourcePromotionStage::ResultsComplete)
        {
            if(!PromotionResult(Context->RecalculatePartyPromotionResults()))return;
            RestorePromotionDialog();
            if(!PromotionResult(Context->CompletePartyPromotion()))return;
            Story->FlushExternalTextKeys();PromotionFlow=EPromotionFlow::None;
            //28159 starts a fresh source eligibility pass after the full return.
            OpenPromotionSelection(PromotionCursorSeconds);return;
        }
        ErrorText=TEXT("Original promotion reached an unexpected prepared-result boundary.");PromotionFlow=EPromotionFlow::Fault;return;
    }
    ErrorText=TEXT("Original promotion continuation disappeared before result return.");PromotionFlow=EPromotionFlow::Fault;
}
void FFd2DosTown::AdvancePromotionFlow(double Seconds)
{
    if(PromotionFlow==EPromotionFlow::Fault)return;
    double Remaining=Seconds;
    if(PromotionFlow==EPromotionFlow::Visual)
    {
        Remaining=AdvancePromotion(Remaining);if(PromotionActive)return;
        PromotionCursorSeconds=PromotionStarted+PromotionElapsed;PromotionReturnCanvas=PromotionCanvas;
        if(!RequestMusic(11,0,PromotionCursorSeconds)){PromotionFlow=EPromotionFlow::Fault;return;}
        if(!PromotionResult(Story->SourceRuntime()->CommitPartyPromotionForm()))return;
        if(!Story->RebuildPartyIconCache(ErrorText)){PromotionFlow=EPromotionFlow::Fault;return;}
        const auto* Unit=PartyUnit(Member);if(!Unit){ErrorText=TEXT("Promoted party member is missing.");PromotionFlow=EPromotionFlow::Fault;return;}
        PromotionFlow=EPromotionFlow::IntroText;
        if(!PromotionPortrait(Unit->form.value,PromotionCursorSeconds)||
           !PromotionResult(Story->SourceRuntime()->BindGlobal(0x3ad9,4,Unit->job+150))||
           !PromotionText(595,0xa951f,true))return;
    }
    while(PromotionFlow!=EPromotionFlow::None&&PromotionFlow!=EPromotionFlow::Fault)
    {
        Remaining=Story->AdvanceExternalText(Remaining,Callbacks.SourceSeconds());
        Story->DrawExternalText(*Assets,PromotionCanvas);++VisualRevision;
        if(Story->Presentation().Faulted){ErrorText=Story->Presentation().Error;PromotionFlow=EPromotionFlow::Fault;return;}
        if(!Story->ExternalTextFinished())return;
        PromotionCursorSeconds=Story->ExternalTextContinuationSeconds();
        const auto Pose0=[&]()
        {
            if(!Story->SetExternalPortraitPose(0,PromotionCanvas,ErrorText)){PromotionFlow=EPromotionFlow::Fault;return false;}
            Story->DrawExternalText(*Assets,PromotionCanvas);++VisualRevision;return true;
        };
        switch(PromotionFlow)
        {
        case EPromotionFlow::GreetingText:
            if(!Pose0())return;
            PromotionFlow=EPromotionFlow::GreetingWait;
            if(!Story->BeginExternalTextWait(!Choices.IsEmpty(),PromotionCanvas,ErrorText)){PromotionFlow=EPromotionFlow::Fault;return;}
            break;
        case EPromotionFlow::GreetingWait:
            RestorePromotionDialog();PromotionFlow=EPromotionFlow::None;
            if(Choices.IsEmpty()){Page=EPage::Interior;MessageId=Num(Interior,TEXT("return_string_id"));}
            else {Story->FlushExternalTextKeys();Page=EPage::Promote;}
            return;
        case EPromotionFlow::ConfirmationText:
            Story->FlushExternalTextKeys();PromotionFlow=EPromotionFlow::None;PromotionConfirmationReady=true;
            Ask(EAction::Promote,PromotionString,EPage::Promote);
            if(!Story->BeginExternalConfirmation(PromotionCanvas,ErrorText)){PromotionFlow=EPromotionFlow::Fault;return;}
            //282A6's4BAC9 has emptied the source key buffer: first DD68 is a
            //no-key observation at the exact136CC return, after four copies.
            Story->AdvanceExternalConfirmation(0.,PromotionCursorSeconds);
            if(Remaining>1.e-10)Story->AdvanceExternalConfirmation(Remaining,Callbacks.SourceSeconds());
            Story->DrawExternalText(*Assets,PromotionCanvas);++VisualRevision;
            if(Story->Presentation().Faulted){ErrorText=Story->Presentation().Error;PromotionFlow=EPromotionFlow::Fault;}
            return;
        case EPromotionFlow::IntroText:
            if(!Pose0())return;Story->FlushExternalTextKeys();PrepareNextPromotionResult();break;
        case EPromotionFlow::GrowthText:
            if(!PromotionResult(Story->SourceRuntime()->CommitPartyPromotionGrowth()))return;
            PrepareNextPromotionResult();break;
        case EPromotionFlow::MoveText:
            PromotionFlow=EPromotionFlow::MoveWait;
            if(!Story->BeginExternalTextWait(false,PromotionCanvas,ErrorText)){PromotionFlow=EPromotionFlow::Fault;return;}
            break;
        case EPromotionFlow::MoveWait:
            if(!PromotionResult(Story->SourceRuntime()->CommitPartyPromotionMove()))return;
            PrepareNextPromotionResult();break;
        default:
            ErrorText=TEXT("Original promotion text returned into a non-text stage.");PromotionFlow=EPromotionFlow::Fault;return;
        }
    }
}

bool FFd2DosTown::PrepareRevivalCash()
{
    CashVisual=Obj(Obj(Interior,TEXT("money_panel")),TEXT("cash_debit"));
    const auto* Strip=Assets->Image(Str(CashVisual,TEXT("image_key")));
    if(!CashVisual||!Strip||Strip->Width!=6||Strip->Height!=99||
       Num(CashVisual,TEXT("digits"))!=8||Num(CashVisual,TEXT("subframes_per_step"))!=9||
       Num(CashVisual,TEXT("frame_wait_milliseconds"))!=10)
    {ErrorText=TEXT("Original cash debit requires its six by99 raw digit strip and timing.");return false;}
    return true;
}
void FFd2DosTown::StartCash(const FFd2IndexedCanvas& Screen,int32 Before,int32 After,double SourceTime)
{
    const auto Digits=[](int32 Amount)
    {
        FString Text=FString::FromInt(Amount);while(Text.Len()<8)Text=TEXT("0")+Text;
        TArray<int32> Out;for(int32 I=0;I<8;++I)Out.Add(Text[I]-TEXT('0'));return Out;
    };
    CashCanvas=Screen;CashDigits=Digits(Before);CashTarget=Digits(After);CashOffsets.Init(0,8);
    CashDuration=Fd2TownSourceClock::Cash(CashDigits,CashTarget);
    CashStarted=SourceTime;CashElapsed=CashRemaining=0.;CashFrameCount=CashDrawCount=0;
    CashActive=true;Page=EPage::CashPresentation;
    if(StepCashDigits())DrawCashFrame();else FinishCash();
}
bool FFd2DosTown::StepCashDigits()
{
    bool Changed=false;
    for(int32 I=0;I<8;++I)
    {
        CashOffsets[I]=CashDigits[I]==CashTarget[I]?0:9;
        if(CashOffsets[I]){CashDigits[I]=(CashDigits[I]+9)%10;Changed=true;}
    }
    CashSubframe=0;return Changed;
}
void FFd2DosTown::DrawCashFrame()
{
    const auto* Strip=Assets->Image(Str(CashVisual,TEXT("image_key")));
    const FIntPoint Origin=Point(CashVisual,TEXT("position"));
    for(int32 I=0;I<8;++I)if(CashOffsets[I])
    {
        //243E3 copies nine opaque rows. There is no transparent pixel test.
        const int32 Row=CashDigits[I]*9+CashOffsets[I]-1;
        for(int32 Y=0;Y<9;++Y)for(int32 X=0;X<6;++X)
            CashCanvas.Pixel(Origin.X+I*6+X,Origin.Y+Y,Strip->Indices[(Row+Y)*6+X]);
        --CashOffsets[I];++CashDrawCount;
    }
    CashRemaining=.01;++CashFrameCount;++VisualRevision;
}
double FFd2DosTown::AdvanceCash(double Seconds)
{
    while(CashActive)
    {
        if(Seconds+1e-12<CashRemaining)
        {CashElapsed+=Seconds;CashRemaining-=Seconds;return 0.;}
        CashElapsed+=CashRemaining;Seconds=FMath::Max(0.,Seconds-CashRemaining);CashRemaining=0.;
        if(++CashSubframe<9){DrawCashFrame();continue;}
        if(StepCashDigits())DrawCashFrame();else FinishCash();
    }
    return Seconds;
}
void FFd2DosTown::FinishCash()
{
    CashActive=false;
    if(!CashRevivalTransaction)return;
    CashRevivalTransaction=false;
    auto* Context=Story->SourceRuntime();
    if(!Context||!Accept(Context->CompletePartyRevival())){Page=EPage::External;return;}
    //27D85..27DAF replace the cash in the saved interior and restore it.
    FFd2IndexedCanvas Screen;Screen.SetPalette(CashCanvas.PaletteColors());DrawInterior(Screen,false);
    if(!RequestMusic(17,1,CashStarted+CashElapsed))return;
    StartRevival(Screen,RevivalBasePalette,CashStarted+CashElapsed);
}

bool FFd2DosTown::PrepareRevival(TArray<FColor>& Base,TArray<FColor>& Current)
{
    RevivalVisual=Obj(Obj(Interior,TEXT("revival")),TEXT("visual"));
    const auto Keeper=Obj(Interior,TEXT("keeper_portrait"));
    const auto& Poses=Arr(Keeper,TEXT("frames"));
    if(!RevivalVisual||Arr(RevivalVisual,TEXT("frames")).Num()!=9||Poses.Num()!=4||
       !Callbacks.ReadSourcePaletteBase||!Callbacks.ReadCurrentPalette||!Callbacks.WriteSourcePalette||!Callbacks.SourceSeconds)
    {ErrorText=TEXT("Original church revival requires its source images, palette owner and BIOS clock.");return false;}
    for(const int32 Pose:{0,3})if(!Assets->Image(Poses[Pose]->AsString()))
    {ErrorText=TEXT("Original church keeper pose is missing.");return false;}
    for(const auto& V:Arr(RevivalVisual,TEXT("frames")))if(!Assets->Image(Str(V->AsObject(),TEXT("image_key"))))
    {ErrorText=TEXT("Original church revival frame is missing.");return false;}
    const auto Fade=Obj(RevivalVisual,TEXT("white_fade"));
    if(Arr(Fade,TEXT("ascending")).Num()!=32||Arr(Fade,TEXT("descending")).Num()!=32)
    {ErrorText=TEXT("Original church palette sequence is missing.");return false;}
    if(!Callbacks.ReadSourcePaletteBase(Base,ErrorText))return false;
    Callbacks.ReadCurrentPalette(Current);
    if(Base.Num()!=256||Current.Num()!=256)
    {ErrorText=TEXT("Original church revival needs all256 source and current DAC colors.");return false;}
    ErrorText.Empty();return true;
}
void FFd2DosTown::OpenRevivalSelection()
{
    //277C2 collects flags&1 only. Price lookup does not test death.
    Action=EAction::Revive;Page=EPage::Revive;Choices.Empty();Index=FirstVisible=0;
    for(int32 I=0;I<static_cast<int32>(Game->State().party.size());++I)
        if(Game->State().party[I].dead)Choices.Add(I);
    const auto R=Obj(Interior,TEXT("revival"));
    if(Choices.IsEmpty())Message(Num(R,TEXT("empty_string_id")),EPage::Interior);
    else Message(Num(R,TEXT("choose_string_id")),EPage::Revive);
}
void FFd2DosTown::RevivalWaitBios(int32 Ticks)
{
    //151F1 compares the signed low16 BIOS counter and adds65536 on wrap.
    //Each call starts from the current integer tick, including after4ms waits.
    const double Now=RevivalStarted+RevivalElapsed;
    const int64 Tick=static_cast<int64>(FMath::FloorToDouble(Now*BiosHz+1e-9));
    RevivalRemaining=FMath::Max(0.,static_cast<double>(Tick+Ticks)/BiosHz-Now);
}
void FFd2DosTown::DrawRevivalPose(int32 Pose)
{
    const auto K=Obj(Interior,TEXT("keeper_portrait"));const auto& Poses=Arr(K,TEXT("frames"));
    const auto P=Point(K,TEXT("position"));
    if(Poses.IsValidIndex(Pose))DrawImage(RevivalCanvas,Poses[Pose]->AsString(),P.X,P.Y);
    ++VisualRevision;
}
void FFd2DosTown::DrawRevivalFrame()
{
    const auto& Frames=Arr(RevivalVisual,TEXT("frames"));const auto F=Frames[RevivalIndex]->AsObject();
    const auto P=Point(RevivalVisual,TEXT("position"));DrawImage(RevivalCanvas,Str(F,TEXT("image_key")),P.X,P.Y);
    ++RevivalFrameCount;++VisualRevision;RevivalWaitBios(Num(F,TEXT("wait_bios_ticks")));
}
void FFd2DosTown::WriteRevivalFade()
{
    const auto F=Obj(RevivalVisual,TEXT("white_fade"));
    const auto& Levels=Arr(F,RevivalStage==ERevivalStage::FadeUp?TEXT("ascending"):TEXT("descending"));
    const int32 Add=static_cast<int32>(Levels[RevivalIndex]->AsNumber());
    TArray<FColor> Colors=RevivalBasePalette;
    for(auto& C:Colors)
    {
        C.R=FMath::Min(63,(C.R>>2)+Add)<<2;
        C.G=FMath::Min(63,(C.G>>2)+Add)<<2;
        C.B=FMath::Min(63,(C.B>>2)+Add)<<2;
    }
    RevivalCanvas.SetPalette(Colors);Callbacks.WriteSourcePalette(Colors);
    ++RevivalPaletteWrites;++VisualRevision;
    RevivalRemaining=Num(F,TEXT("step_wait_ms"))*.001;
}
void FFd2DosTown::StartRevival(const FFd2IndexedCanvas& Screen,const TArray<FColor>& Base,double SourceTime)
{
    RevivalCanvas=Screen;RevivalBasePalette=Base;RevivalStarted=SourceTime;RevivalElapsed=0.;
    RevivalFrameCount=RevivalPaletteWrites=RevivalIndex=0;RevivalActive=true;
    RevivalStage=ERevivalStage::InitialWait;Page=EPage::RevivalPresentation;
    DrawRevivalPose(Num(RevivalVisual,TEXT("keeper_pose_before")));
    RevivalWaitBios(Num(RevivalVisual,TEXT("initial_wait_bios_ticks")));
}
void FFd2DosTown::StepRevival()
{
    const auto F=Obj(RevivalVisual,TEXT("white_fade"));
    switch(RevivalStage)
    {
    case ERevivalStage::InitialWait:
        RevivalStage=ERevivalStage::Frames;RevivalIndex=0;DrawRevivalFrame();return;
    case ERevivalStage::Frames:
        if(++RevivalIndex<Arr(RevivalVisual,TEXT("frames")).Num()){DrawRevivalFrame();return;}
        RevivalStage=ERevivalStage::FadeUp;RevivalIndex=0;WriteRevivalFade();return;
    case ERevivalStage::FadeUp:
        if(++RevivalIndex<Arr(F,TEXT("ascending")).Num()){WriteRevivalFade();return;}
        RevivalStage=ERevivalStage::Peak;RevivalWaitBios(Num(F,TEXT("peak_wait_bios_ticks")));return;
    case ERevivalStage::Peak:
        RevivalStage=ERevivalStage::FadeDown;RevivalIndex=0;WriteRevivalFade();return;
    case ERevivalStage::FadeDown:
        if(++RevivalIndex<Arr(F,TEXT("descending")).Num()){WriteRevivalFade();return;}
        RevivalStage=ERevivalStage::FinalWait;RevivalWaitBios(Num(RevivalVisual,TEXT("final_wait_bios_ticks")));return;
    case ERevivalStage::FinalWait:
        DrawRevivalPose(Num(RevivalVisual,TEXT("keeper_pose_after")));RevivalActive=false;
        //27DC9 follows26289 RET even if span17 has not reached its audio end.
        if(!RequestMusic(11,1,RevivalStarted+RevivalElapsed))return;OpenRevivalSelection();return;
    }
}
void FFd2DosTown::AdvanceRevival(double Seconds)
{
    while(RevivalActive)
    {
        if(Seconds+1e-12<RevivalRemaining)
        {RevivalElapsed+=Seconds;RevivalRemaining-=Seconds;return;}
        const double Used=RevivalRemaining;RevivalElapsed+=Used;Seconds=FMath::Max(0.,Seconds-Used);
        RevivalRemaining=0.;StepRevival();
    }
}
bool FFd2DosTown::RequestMusic(int32 Track,int32 LoopCount,double Seconds)
{
    if(Seconds<0.)
    {if(!Callbacks.SourceSeconds){ErrorText=TEXT("Original town music has no source clock");return false;}Seconds=Callbacks.SourceSeconds();}
    if(!Callbacks.RequestMusic){ErrorText=TEXT("Original town music has no synchronous owner");return false;}
    if(!Callbacks.RequestMusic(Track,LoopCount,Seconds,ErrorText))return false;
    return true;
}
void FFd2DosTown::Queue(EFd2TownRequest K,int32 V){Requests.Add({K,V});}
bool FFd2DosTown::DrainRequest(FFd2TownRequest& R){if(Requests.IsEmpty())return false;R=Requests[0];Requests.RemoveAt(0);return true;}
int32 FFd2DosTown::Phase() const{return (static_cast<int64>(Time*BiosHz)/2+2)%4;}
int32 FFd2DosTown::Frame(int32 Ticks) const{const int32 P=(static_cast<int64>(Time*BiosHz)/FMath::Max(1,Ticks))%4;return P==3?1:P;}
int32 FFd2DosTown::Selected() const{return Choices.IsValidIndex(Index)?Choices[Index]:-1;}
const fd2::Unit* FFd2DosTown::PartyUnit(int32 I) const
{return Game&&I>=0&&I<static_cast<int32>(Game->State().party.size())?&Game->State().party[I]:nullptr;}

void FFd2DosTown::OpenInterior(int32 Option)
{
    static const TCHAR* Names[]={TEXT("tavern"),TEXT("equipment_shop"),TEXT(""),TEXT("item_shop"),TEXT("church"),TEXT("secret_shop")};
    if(Option<0||Option>5||Option==2)return;
    Interior=Obj(Obj(Ui,TEXT("interiors")),Names[Option]);TownOption=Option;Page=EPage::Interior;MenuIndex=0;Action=EAction::None;
    NameSid=SecondarySid=-1;MessageId=Num(Interior,TEXT("greeting_string_id"),-1);
    if(!RequestMusic(Num(Obj(Town,TEXT("interior_music_spans")),Names[Option],-1),0))return;
}
void FFd2DosTown::OpenParty(EAction Purpose)
{
    Action=Purpose;Choices.Empty();Index=FirstVisible=0;Page=EPage::Party;
    for(int32 I=0;I<static_cast<int32>(Game->State().party.size());++I)
    {
        const auto& U=Game->State().party[I];
        if(Purpose==EAction::Buy)
        {
            const auto* Item=Game->FindItem(fd2::ItemId(ItemId));
            if(Item&&Item->type<32)
            {
                const auto& Types=Arr(Assets->Data(),TEXT("equip_types"));bool Allowed=false;
                if(Types.IsValidIndex(U.job))for(const auto& T:Types[U.job]->AsArray())if(static_cast<int32>(T->AsNumber())==Item->type)Allowed=true;
                if(!Allowed)continue;
            }
        }
        Choices.Add(I);
    }
    if(Choices.IsEmpty())Message(Num(Interior,TEXT("no_eligible_recipient_string_id"),505),EPage::Stock);
}
void FFd2DosTown::OpenInventory(EAction Purpose,int32 I)
{
    Action=Purpose;Member=I;Choices.Empty();Index=FirstVisible=0;Page=EPage::Inventory;
    if(const auto* U=PartyUnit(I))for(int32 Slot=0;Slot<8;++Slot)if(!U->inventory[Slot].Empty())Choices.Add(Slot);
    if(Choices.IsEmpty())Message(Num(Interior,TEXT("empty_inventory_string_id"),509),EPage::Party);
}
void FFd2DosTown::OpenStock()
{
    Action=EAction::Buy;Choices.Empty();Index=FirstVisible=0;Page=EPage::Stock;
    const TCHAR* Key=TownOption==1?TEXT("equipment_shop"):TownOption==3?TEXT("item_shop"):TEXT("secret_shop");
    for(const auto& V:Arr(Shop,Key))Choices.AddUnique(V->AsNumber());
    if(Game->IsEasy()){
        if(TownOption==1)for(int32 Id:fd2::EasyEquipment)Choices.AddUnique(Id);
        if(TownOption==3)
        {
            for(int32 Id:fd2::EasyPromotionItems)Choices.AddUnique(Id);
            Choices.AddUnique(96); //風精之羽; original price and item effect stay in the source record
            Choices.AddUnique(fd2::EasyExperiencePillId);
            Choices.AddUnique(fd2::EasyRunningPillId);
        }
    }
}
void FFd2DosTown::OpenRecipients()
{
    Choices.Empty();for(int32 I=0;I<static_cast<int32>(Game->State().party.size());++I)if(I!=Member)Choices.Add(I);
    Index=FirstVisible=0;Page=EPage::Recipient;
}
void FFd2DosTown::Ask(EAction Purpose,int32 Sid,EPage Back)
{ConfirmAction=Purpose;MessageId=Sid;ReturnPage=Back;ConfirmationIndex=0;Page=EPage::Confirm;}
void FFd2DosTown::Message(int32 Sid,EPage Back){MessageId=Sid;ReturnPage=Back;Page=EPage::Message;}
bool FFd2DosTown::Accept(const fd2::CommandResult& R,int32 Sid)
{if(R){ErrorText.Empty();return true;}ErrorText=UTF8_TO_TCHAR(R.message.c_str());Message(Sid,Page);return false;}

void FFd2DosTown::OpenDeployment()
{
    bSavingBeforeIntro=false;bDeploymentCommitted=false;
    if(bSkipTown)Previous.Clear(0);else DrawOuter(Previous);
    const int32 Goal=SourceChapterIndex>26?19:15;
    //23F00..23F22 skips28670 only in the normal-town caller. The skip-town
    //23A99 caller always enters the selection routine, even at exactlyGoal+1.
    if(!bSkipTown&&static_cast<int32>(Game->State().party.size())<=Goal+1)
    {Queue(EFd2TownRequest::ContinueIntro);Page=EPage::External;return;}
    DeploymentSelected.Init(false,FMath::Max(0,static_cast<int32>(Game->State().party.size())-1));
    DeploymentCount=Goal;Index=0;FirstVisible=0;Page=EPage::Deploy;
}
bool FFd2DosTown::ReorderDeployment(const std::vector<fd2::PartyIndex>& Order)
{
    const auto Result=Story->SourceRuntime()->ReorderParty(Order);
    if(!Result.ok){ErrorText=UTF8_TO_TCHAR(Result.message.c_str());Page=EPage::External;return false;}
    //2899A..28A00 and29077..290D0 rebuildE761 in the new party order.
    //The original caller discardsEAX; persistent record+2 is not rewritten.
    if(!Story->RebuildPartyIconCache(ErrorText)){Page=EPage::External;return false;}
    return true;
}
bool FFd2DosTown::MoveDeploymentIdentityFirst(int32 Identity)
{
    //28F8B scans source identity+8, retaining its last matching nonleader slot.
    int32 Found=-1;
    for(int32 I=1;I<static_cast<int32>(Game->State().party.size());++I)
        if(Game->State().party[I].sourceIdentityByte8==Identity)Found=I;
    if(Found<0){ErrorText=TEXT("Original28F8B requires its previously validated party identity");Page=EPage::External;return false;}
    std::vector<fd2::PartyIndex> Order;Order.emplace_back(0);Order.emplace_back(Found);
    for(int32 I=1;I<static_cast<int32>(Game->State().party.size());++I)if(I!=Found)Order.emplace_back(I);
    return ReorderDeployment(Order);
}
void FFd2DosTown::CommitDeploymentSelection()
{
    std::vector<fd2::PartyIndex> Order;Order.emplace_back(0);
    for(int32 I=0;I<DeploymentSelected.Num();++I)if(DeploymentSelected[I])Order.emplace_back(I+1);
    for(int32 I=0;I<DeploymentSelected.Num();++I)if(!DeploymentSelected[I])Order.emplace_back(I+1);
    //28837 calls28EBF before required-member checks or the658 confirmation.
    //There is no rollback on a later validation failure,No orEscape.
    if(!ReorderDeployment(Order))return;bDeploymentCommitted=true;
    const int32 Chapter=SourceChapterIndex;
    for(const auto& V:Arr(Obj(Ui,TEXT("deployment")),TEXT("required_member_checks")))
    {
        const auto R=V->AsObject();bool Applies=Num(R,TEXT("chapter_index"),-1)==Chapter;
        for(const auto& C:Arr(R,TEXT("chapter_index")))Applies|=C->AsNumber()==Chapter;
        if(R->HasField(TEXT("chapter_index_min")))Applies|=Chapter>=Num(R,TEXT("chapter_index_min"));
        if(!Applies)continue;TArray<int32> Required;
        if(R->HasTypedField<EJson::Number>(TEXT("source_identity")))Required.Add(Num(R,TEXT("source_identity")));
        for(const auto& Id:Arr(R,TEXT("source_identity")))Required.Add(Id->AsNumber());
        for(int32 Id:Required)
        {
            bool Present=false,Chosen=false;
            for(int32 P=0;P<static_cast<int32>(Game->State().party.size());++P)
                if(Game->State().party[P].sourceIdentityByte8==Id)
                {Present=true;Chosen|=P>=1&&P<=DeploymentCount;}
            //28B81 reads the newly committed slots1..Goal, excluding leader0.
            //Only chapter16's30BE1(18) makes absence waive the requirement.
            if(!Chosen&&(Present||!R->HasField(TEXT("condition"))))
            {NameSid=Id+1;Message(657,EPage::Deploy);return;}
        }
    }
    if(Chapter==17||Chapter==19||Chapter>25)
    {if(!MoveDeploymentIdentityFirst(9))return;}
    else if(Chapter==20){if(!MoveDeploymentIdentityFirst(21))return;}
    else if(Chapter==21||Chapter==22){if(!MoveDeploymentIdentityFirst(24))return;}
    else if(Chapter==25)
    {if(!MoveDeploymentIdentityFirst(9)||!MoveDeploymentIdentityFirst(29))return;}
    Ask(EAction::Leave,Num(Obj(Ui,TEXT("deployment")),TEXT("confirmation_string_id")),EPage::Deploy);
}
void FFd2DosTown::FinishDeployment(bool Continue)
{
    bDeploymentCommitted=false;DeploymentSelected.Empty();
    if(Continue){Queue(EFd2TownRequest::ContinueIntro);Page=EPage::External;return;}
    //23F3F returns0 to the normal-town caller.23AAA immediately reenters
    //28670 in a skip-town chapter;28692 clears the new selection array.
    if(bSkipTown)OpenDeployment();else Page=EPage::Outer;
}
void FFd2DosTown::MoveChoice(int32 Delta,bool Wrap)
{
    const int32 N=Page==EPage::Deploy?DeploymentSelected.Num():Choices.Num();if(N==0)return;
    Index=Wrap?(Index+Delta%N+N)%N:FMath::Clamp(Index+Delta,0,N-1);
    if(Page==EPage::SaveSlots)
    {
        while(Index<FirstVisible)FirstVisible=FMath::Max(0,FirstVisible-1);
        while(Index>=FirstVisible+4)FirstVisible+=1;
        return;
    }
    const bool ThreeRows=Page==EPage::Revive||Page==EPage::Promote;
    const int32 Size=ThreeRows?3:6,Step=ThreeRows?1:2;
    while(Index<FirstVisible)FirstVisible=FMath::Max(0,FirstVisible-Step);
    while(Index>=FirstVisible+Size)FirstVisible+=Step;
}

void FFd2DosTown::Choose()
{
    auto* Context=Story->SourceRuntime();if(!Context)return;
    if(Page==EPage::Outer)
    {
        if(!RequestMusic(-1,0))return; //23E7F precedes every normal selected branch, including deployment.
        if(TownOption==2)Ask(EAction::Leave,Num(Town,TEXT("exit_prompt_string_id")),EPage::Outer);else OpenInterior(TownOption);return;
    }
    if(Page==EPage::Interior)
    {
        const auto& Buttons=Arr(Interior,TEXT("menu_buttons"));if(!Buttons.IsValidIndex(MenuIndex))return;
        const FString Name=Str(Buttons[MenuIndex]->AsObject(),TEXT("action"));
        if(Name==TEXT("buy")){OpenStock();return;}
        if(Name==TEXT("sell")){OpenParty(EAction::Sell);return;}
        if(Name==TEXT("equip")){OpenParty(EAction::Equip);return;}
        if(Name==TEXT("give")){OpenParty(EAction::Give);return;}
        if(Name==TEXT("info")){OpenParty(EAction::Info);return;}
        if(Name==TEXT("save")||Name==TEXT("load"))
        {Action=Name==TEXT("save")?EAction::Save:EAction::Load;Page=EPage::SaveSlots;
         const int32 SlotCount=Callbacks.SaveSlots?FMath::Max(4,Callbacks.SaveSlots().Num()):4;
         Choices.Reset();for(int32 S=0;S<SlotCount;++S)Choices.Add(S);
         Index=FirstVisible=0;return;}
        if(Name==TEXT("exit")){Ask(EAction::Exit,Num(Interior,TEXT("exit_prompt_string_id")),EPage::Interior);return;}
        if(Name==TEXT("revive")){OpenRevivalSelection();return;}
        if(Name==TEXT("promote")){OpenPromotionSelection();return;}
        return;
    }
    if(Page==EPage::Stock)
    {
        ItemId=Selected();const auto* It=Game->FindItem(fd2::ItemId(ItemId));if(!It)return;
        NameSid=181+ItemId;NumberValue=It->price;
        Ask(EAction::Buy,Num(Interior,TEXT("buy_confirm_string_id")),EPage::Stock);return;
    }
    if(Page==EPage::Party)
    {
        Member=Selected();if(!PartyUnit(Member))return;
        if(Action==EAction::Info){Page=EPage::InfoItems;StatsReturn=Page;if(Game->IsEasy()&&Fd2DosNumbers::NeedsDetail(*PartyUnit(Member)))Page=EPage::InfoStats;return;}
        if(Action==EAction::Buy){Execute(EAction::Buy);return;}
        OpenInventory(Action,Member);return;
    }
    if(Page==EPage::Inventory)
    {
        InventorySlot=Selected();const auto* U=PartyUnit(Member);if(!U||InventorySlot<0)return;
        ItemId=U->inventory[InventorySlot].item.value;NameSid=181+ItemId;
        if(Action==EAction::Sell){const auto* It=Game->FindItem(fd2::ItemId(ItemId));NumberValue=It?It->price*3/4:0;Ask(EAction::Sell,Num(Interior,TEXT("sell_confirm_string_id")),EPage::Inventory);}
        else if(Action==EAction::Equip)Execute(EAction::Equip);else OpenRecipients();return;
    }
    if(Page==EPage::Recipient)
    {
        Recipient=Selected();const auto* U=PartyUnit(Recipient);if(!U)return;
        bool Full=true;for(const auto& S:U->inventory)if(S.Empty())Full=false;
        if(Full){Choices={0,1,2,3,4,5,6,7};Index=FirstVisible=0;Page=EPage::Exchange;}
        else Execute(EAction::Give);return;
    }
    if(Page==EPage::Exchange){Execute(EAction::Give);return;}
    if(Page==EPage::Revive||Page==EPage::Promote)
    {
        Member=Selected();const auto* U=PartyUnit(Member);if(!U)return;NameSid=U->sourceIdentityByte8+1;
        const bool Revive=Page==EPage::Revive;NumberValue=0;
        if(!Revive){NameSid=U->form.value+1;OpenPromotionConfirmation();return;}
        if(Revive&&!Accept(Context->PartyRevivalCost(fd2::PartyIndex(Member),NumberValue)))return;
        Ask(Revive?EAction::Revive:EAction::Promote,Num(Obj(Interior,Revive?TEXT("revival"):TEXT("promotion")),TEXT("confirm_string_id")),Page);return;
    }
    if(Page==EPage::SaveSlots)
    {
        const auto Slots=Callbacks.SaveSlots?Callbacks.SaveSlots():TArray<FFd2TownSaveSlot>();
        if(Action==EAction::Load&&(!Slots.IsValidIndex(Index)||!Slots[Index].Occupied))return;
        Queue(Action==EAction::Save?EFd2TownRequest::Save:EFd2TownRequest::Load,Index);ReturnPage=EPage::SaveSlots;Page=EPage::External;return;
    }
    if(Page==EPage::Deploy)
    {
        if(!DeploymentSelected.IsValidIndex(Index))return;
        DeploymentSelected[Index]=!DeploymentSelected[Index];
        if(Callbacks.PresentationCue)Callbacks.PresentationCue(DeploymentSelected[Index]?TEXT("deploy_pick"):TEXT("deploy_drop"));
        int32 Count=0;for(bool B:DeploymentSelected)Count+=B?1:0;
        if(Count==DeploymentCount)CommitDeploymentSelection();else MoveChoice(1,true);return;
    }
    if(Page==EPage::Confirm){Confirm(ConfirmationIndex==0);return;}
    if(Page==EPage::Message)
    {if(bDeploymentCommitted){FinishDeployment(false);return;}
     Page=ReturnPage;if(TownOption==4&&MessageId==588&&Page==EPage::Interior)MessageId=Num(Interior,TEXT("return_string_id"));return;}
    if(Page==EPage::InfoStats){Page=StatsReturn;return;}
    if(Page==EPage::InfoItems||Page==EPage::InfoSpells)
    {const auto* U=PartyUnit(Member);if(Page==EPage::InfoItems&&U&&U->spellMask)Page=EPage::InfoSpells;else Page=EPage::Party;return;}
}

bool FFd2DosTown::FinishPromotionConfirmation()
{
    if(!Story->ExternalConfirmationFinished())return true;
    const bool Yes=Story->ExternalConfirmationResult()==1 && Story->ExternalConfirmationSelection()==0;
    if(!Story->CloseExternalConfirmation(ErrorText)){PromotionFlow=EPromotionFlow::Fault;return false;}
    Story->DrawExternalText(*Assets,PromotionCanvas);++VisualRevision;
    //282B2 removes buttons;282B7 then closes the actual question before the
    //caller tests its retained selection/return and enters2D274 or the list.
    RestorePromotionDialog();PromotionConfirmationReady=false;Confirm(Yes);return true;
}

void FFd2DosTown::Confirm(bool Yes)
{
    const EAction Purpose=ConfirmAction;Page=ReturnPage;
    if(Purpose==EAction::SkipSave)
    {
        if(Yes){bSavingBeforeIntro=true;Action=EAction::Save;Page=EPage::SaveSlots;
                const int32 SlotCount=Callbacks.SaveSlots?FMath::Max(4,Callbacks.SaveSlots().Num()):4;
                Choices.Reset();for(int32 S=0;S<SlotCount;++S)Choices.Add(S);
                Index=0;FirstVisible=0;}
        else OpenDeployment();return;
    }
    if(Purpose==EAction::Leave&&bDeploymentCommitted){FinishDeployment(Yes);return;}
    if(Purpose==EAction::Promote)PromotionConfirmationReady=false;
    if(!Yes){if(Purpose==EAction::BuyEquip)OpenStock();else if(Purpose==EAction::Promote)OpenPromotionSelection();return;}
    if(Purpose==EAction::Buy){OpenParty(EAction::Buy);return;}
    if(Purpose==EAction::Leave){OpenDeployment();return;}
    Execute(Purpose);
}

void FFd2DosTown::Execute(EAction Purpose)
{
    auto* C=Story->SourceRuntime();if(!C)return;
    const auto Cue=[&](const TCHAR* Name){if(Callbacks.PresentationCue)Callbacks.PresentationCue(FName(Name));};
    if(Purpose==EAction::Buy)
    {
        const auto* U=PartyUnit(Member);if(!U)return;int32 Empty=-1;for(int32 I=0;I<8;++I)if(U->inventory[I].Empty()){Empty=I;break;}
        if(Empty<0){NameSid=U->sourceIdentityByte8+1;Message(Num(Interior,TEXT("full_inventory_string_id")),EPage::Party);return;}
        const auto* It=Game->FindItem(fd2::ItemId(ItemId));
        // An unaffordable purchase is an ordinary shop dialogue. Accept's
        // ErrorText is reserved for a failed runtime transaction and freezes
        // the host, so reject here before invoking the source transaction.
        if(It&&It->price>=0&&Game->State().gold<It->price)
        {Cue(TEXT("error"));Message(Num(Interior,TEXT("insufficient_gold_string_id"),504),EPage::Party);return;}
        if(!Accept(C->BuyParty(fd2::PartyIndex(Member),fd2::ItemId(ItemId)),Num(Interior,TEXT("insufficient_gold_string_id"),504)))return;
        Cue(TEXT("coin_pay"));InventorySlot=Empty;
        if(It&&It->type<32)Ask(EAction::BuyEquip,Num(Interior,TEXT("equip_purchase_string_id"),507),EPage::Stock);
        else OpenStock();return;
    }
    if(Purpose==EAction::Sell)
    {if(Accept(C->SellParty(fd2::PartyIndex(Member),InventorySlot))){Cue(TEXT("coin_gain"));OpenInventory(EAction::Sell,Member);}return;}
    if(Purpose==EAction::Equip||Purpose==EAction::BuyEquip)
    {
        const auto* U=PartyUnit(Member);
        //197A6 calls1990B before the transaction. Ordinary ineligibility
        //returns to1976A with the same list/cursor, no fatal error or dialogue.
        if(U&&InventorySlot>=0&&InventorySlot<8&&!U->inventory[InventorySlot].Empty()&&
           Game->FindItem(U->inventory[InventorySlot].item)&&U->job>=0&&U->job<29&&
           !Game->CanEquip(*U,U->inventory[InventorySlot].item))
        {if(Purpose==EAction::BuyEquip)OpenStock();return;}
        const auto* Equipment=U&&InventorySlot>=0&&InventorySlot<8?Game->FindItem(U->inventory[InventorySlot].item):nullptr;
        const bool Weapon=Equipment&&Equipment->type<21;
        if(Accept(C->EquipParty(fd2::PartyIndex(Member),InventorySlot)))
        {Cue(Weapon?TEXT("equip_weapon"):TEXT("equip_armor"));if(Purpose==EAction::BuyEquip)OpenStock();else OpenInventory(EAction::Equip,Member);}return;
    }
    if(Purpose==EAction::Give)
    {const int32 Exchange=Page==EPage::Exchange?Selected():-1;if(Accept(C->GivePartyItem(fd2::PartyIndex(Member),InventorySlot,fd2::PartyIndex(Recipient),Exchange))){Cue(TEXT("give"));OpenInventory(EAction::Give,Member);}return;}
    if(Purpose==EAction::Revive)
    {
        int Cost=0;if(!Accept(C->PartyRevivalCost(fd2::PartyIndex(Member),Cost)))return;
        // Source27Cxx rejects an unaffordable request before preparing the
        // ceremony. This is an ordinary SID504 dialogue, not a host fault.
        if(Game->State().gold<Cost)
        {Cue(TEXT("error"));Message(Num(Obj(Interior,TEXT("revival")),TEXT("insufficient_gold_string_id"),504),EPage::Revive);return;}
        TArray<FColor> Base,Current;if(!PrepareRevival(Base,Current)||!PrepareRevivalCash())return;
        const int32 Before=Game->State().gold;
        //16F2D has removed the yes/no buttons, preserving its question text.
        FFd2IndexedCanvas Screen;Screen.SetPalette(Current);DrawPrompt(Screen,false,false);
        if(!Accept(C->BeginPartyRevival(fd2::PartyIndex(Member))))return;
        Cue(TEXT("coin_pay"));RevivalBasePalette=Base;CashRevivalTransaction=true;
        StartCash(Screen,Before,Game->State().gold,Callbacks.SourceSeconds());return;
    }
    if(Purpose==EAction::Promote)
    {
        const auto* Unit=PartyUnit(Member);fd2::ResourceIndex Target;
        if(!Unit||!ResolvePromotionTarget(Member,Target))
        {Cue(TEXT("error"));OpenPromotionSelection();return;}
        TArray<FColor> Base,Current;if(!PreparePromotionVisual(Unit->form.value,Target.value,Base,Current))return;
        //282B7 calls240DE after16F2D: the question has already disappeared.
        //The complete source church screen is saved before282FB item removal.
        FFd2IndexedCanvas Screen;Screen.SetPalette(Current);DrawInterior(Screen,false);
        if(!Accept(C->BeginPartyPromotion(fd2::PartyIndex(Member))))return;
        PromotionFlow=EPromotionFlow::Visual;PromotionString=-1;PromotionTextCalls=PromotionScrollCalls=PromotionRestoreCopies=0;
        const double Started=Callbacks.SourceSeconds();
        if(!RequestMusic(16,1,Started))return;
        StartPromotionVisual(Screen,Base,Started);return;
    }
    if(Purpose==EAction::Exit)
    {Message(Num(Interior,TEXT("exit_followup_string_id")),EPage::Interior);ExitAt=Time+0.2;} // 0x26C03:35052(200)
}
void FFd2DosTown::Cancel()
{
    if(Page==EPage::InfoStats){Page=StatsReturn;return;}
    if(Page==EPage::External)return;
    if(Page==EPage::InfoItems||Page==EPage::InfoSpells){Choose();return;}
    if(Page==EPage::Confirm){Confirm(false);return;}
    if(Page==EPage::Message)
    {if(bDeploymentCommitted){FinishDeployment(false);return;}
     Page=ReturnPage;if(TownOption==4&&MessageId==588&&Page==EPage::Interior)MessageId=Num(Interior,TEXT("return_string_id"));return;}
    if(Page==EPage::Outer)return;
    if(Page==EPage::Interior){if(!RequestMusic(Num(Town,TEXT("music_span")),0))return;Page=EPage::Outer;Interior.Reset();return;}
    if(Page==EPage::SaveSlots&&bSavingBeforeIntro){OpenDeployment();return;}
    if(Page==EPage::Deploy){FinishDeployment(false);return;}
    if(Page==EPage::Inventory){OpenParty(Action);return;}
    if(Page==EPage::Recipient||Page==EPage::Exchange){OpenInventory(EAction::Give,Member);return;}
    if(Page==EPage::Party&&Action==EAction::Buy){OpenStock();return;}
    Page=EPage::Interior;
}
bool FFd2DosTown::HandleKey(const FKey& Key,bool Shift,bool Ctrl,bool Alt)
{
    if(!bActive)return false;
    if(PromotionConfirmationReady&&Page==EPage::Confirm)
    {
        Story->HandleExternalConfirmationKey(Key,Callbacks.SourceSeconds());
        ConfirmationIndex=Story->ExternalConfirmationSelection();
        if(Story->Presentation().Faulted){ErrorText=Story->Presentation().Error;PromotionFlow=EPromotionFlow::Fault;return true;}
        FinishPromotionConfirmation();return true;
    }
    if(PromotionFlow!=EPromotionFlow::None)
    {if(PromotionFlow!=EPromotionFlow::Visual&&PromotionFlow!=EPromotionFlow::Fault&&!Key.IsModifierKey())Story->ConfirmExternalText();return true;}
    if(PresentationActive()||Page==EPage::External||ExitAt>=0.)return true;
    if(Page==EPage::InfoStats){Page=StatsReturn;return true;}
    if(Key==EKeys::Tab&&Game->IsEasy()&&(Page==EPage::InfoItems||Page==EPage::InfoSpells||Page==EPage::Inventory))
    {StatsReturn=Page;Page=EPage::InfoStats;return true;}
    if(Page==EPage::Message){Choose();return true;}
    // 0x1439F(0) advances each information page on any key.
    if(Page==EPage::InfoItems||Page==EPage::InfoSpells){Choose();return true;}
    if(Key==EKeys::Escape){Cancel();return true;}
    if(Page==EPage::Outer)
    {
        const FKey Keys[]={EKeys::F1,EKeys::F2,EKeys::F3,EKeys::F4,EKeys::F5,EKeys::F6,EKeys::F7,EKeys::F8,EKeys::F9,EKeys::F10};
        for(int32 I=0;I<10;++I)if(Key==Keys[I])
        {const int32 Scan=Alt?0x68 + I:Ctrl?0x5E + I:Shift?0x54 + I:0;
         if(Scan&&Scan==Num(Shop,TEXT("secret_scan_code"))&&TownOption==Num(Shop,TEXT("secret_from_option")))TownOption=5;}
        if(Key==EKeys::Left)TownOption=(TownOption+1)%5;
        if(Key==EKeys::Right)TownOption=(TownOption+4)%5;
    }
    else if(Page==EPage::Interior)
    {if(Key==EKeys::Left)MenuIndex=(MenuIndex+3)%4;if(Key==EKeys::Right)MenuIndex=(MenuIndex+1)%4;}
    else if(Page==EPage::Confirm)
    {if(Key==EKeys::Left)ConfirmationIndex=0;if(Key==EKeys::Right)ConfirmationIndex=1;}
    else if(Page==EPage::SaveSlots&&Choices.Num()>4)
    {
        if(Key==EKeys::Left){if(Index>=4)MoveChoice(-4);}
        if(Key==EKeys::Right){if(Index+4<Choices.Num())MoveChoice(4);}
        if(Key==EKeys::Up)MoveChoice(-1);
        if(Key==EKeys::Down)MoveChoice(1);
    }
    else
    {
        const bool Single=Page==EPage::Revive||Page==EPage::Promote||Page==EPage::SaveSlots;
        const int32 Columns=Page==EPage::Deploy?10:Single?1:2;
        if(Key==EKeys::Left)MoveChoice(-1,Page==EPage::Deploy);
        if(Key==EKeys::Right)MoveChoice(1,Page==EPage::Deploy);
        if(Key==EKeys::Up)MoveChoice(-Columns);
        if(Key==EKeys::Down)MoveChoice(Columns);
    }
    if(Key==EKeys::Enter||Key==EKeys::SpaceBar)Choose();return true;
}
bool FFd2DosTown::HandlePointer(FIntPoint P,bool Click)
{
    if(!bActive)return false;
    if(PromotionConfirmationReady&&Page==EPage::Confirm)
    {
        for(const auto& Value:Arr(Obj(Ui,TEXT("confirmation")),TEXT("options")))
        {
            const auto Option=Value->AsObject();
            if(!Inside(P,Point(Option,TEXT("position")),FIntPoint(24,16)))continue;
            const int32 SelectedButton=Num(Option,TEXT("id"));
            Story->HandleExternalConfirmationKey(SelectedButton?EKeys::Right:EKeys::Left,Callbacks.SourceSeconds());
            ConfirmationIndex=Story->ExternalConfirmationSelection();
            if(Click)Story->HandleExternalConfirmationKey(EKeys::Enter,Callbacks.SourceSeconds());
            FinishPromotionConfirmation();break;
        }
        return true;
    }
    if(PromotionFlow!=EPromotionFlow::None)
    {if(Click&&PromotionFlow!=EPromotionFlow::Visual&&PromotionFlow!=EPromotionFlow::Fault)Story->ConfirmExternalText();return true;}
    if(PresentationActive()||ExitAt>=0.)return true;
    if(Page==EPage::InfoStats||Page==EPage::InfoItems||Page==EPage::InfoSpells){if(Click)Choose();return true;}
    if(Page==EPage::Outer)
    {const auto& Points=Arr(Backdrop,TEXT("marker_positions"));for(int32 I=0;I<FMath::Min(5,Points.Num());++I){const auto& A=Points[I]->AsArray();if(A.Num()==2&&Inside(P,FIntPoint(A[0]->AsNumber(),A[1]->AsNumber()),FIntPoint(24,24))){TownOption=I;if(Click)Choose();return true;}}}
    else if(Page==EPage::Interior)
    {for(const auto& V:Arr(Interior,TEXT("menu_buttons"))){auto O=V->AsObject();if(Inside(P,Point(O,TEXT("position")),Point(O,TEXT("size")))){MenuIndex=Num(O,TEXT("id"));if(Click)Choose();return true;}}}
    else if(Page==EPage::Confirm)
    {for(const auto& V:Arr(Obj(Ui,TEXT("confirmation")),TEXT("options"))){auto O=V->AsObject();if(Inside(P,Point(O,TEXT("position")),FIntPoint(24,16))){ConfirmationIndex=Num(O,TEXT("id"));if(Click)Choose();return true;}}}
    else if(Page==EPage::Deploy)
    {const int32 Col=(P.X-23)/28,Row=(P.Y-100)/30,I=Row*10+Col;if(P.X>=23&&P.Y>=100&&Col>=0&&Col<10&&DeploymentSelected.IsValidIndex(I)){Index=I;if(Click)Choose();return true;}}
    else if(Page==EPage::SaveSlots&&Choices.Num()>4)
    {
        if(P.Y>=117&&P.Y<117+4*19&&P.X>=8&&P.X<297)
        {
            const int32 Col=P.X>=150?1:0,I=Col*4+(P.Y-117)/19;
            if(Choices.IsValidIndex(I))
            {
                Index=I;
                while(Index<FirstVisible)FirstVisible=FMath::Max(0,FirstVisible-1);
                while(Index>=FirstVisible+4)FirstVisible+=1;
                if(Click)Choose();
                return true;
            }
        }
    }
    else if(Page!=EPage::External&&Page!=EPage::Message)
    {
        const bool Single=Page==EPage::Revive||Page==EPage::Promote||Page==EPage::SaveSlots;
        const int32 Rows=Page==EPage::SaveSlots?4:3,Pitch=Page==EPage::SaveSlots?19:26;
        if(P.Y>=117&&P.Y<117+Rows*Pitch&&P.X>=8&&P.X<297)
        {const int32 Col=Single?0:(P.X>=150?1:0),I=FirstVisible+((P.Y-117)/Pitch)*(Single?1:2)+Col;if(Choices.IsValidIndex(I)){Index=I;if(Click)Choose();return true;}}
    }
    if(Page==EPage::Message&&Click)Choose();return true;
}

void FFd2DosTown::CompleteExternalRequest(bool Success,const FString& Error)
{
    if(!bActive||Page!=EPage::External)return;
    if(!Success){ErrorText=Error;Page=ReturnPage;return;}
    if(Action==EAction::Save)
    {if(bSavingBeforeIntro)OpenDeployment();else Message(Num(Obj(Obj(Ui,TEXT("interior_common")),TEXT("save_slots")),TEXT("saved_string_id"),660),EPage::SaveSlots);}
    else Page=ReturnPage;
}

TArray<int32> FFd2DosTown::Tokens(int32 Sid,int32 Depth) const
{
    if(Game->IsEasy() && fd2::IsEasyPill(Sid-181))return Fd2DosEasyItems::Name(Sid-181);
    TArray<int32> Out;if(Depth>4)return Out;const auto& Strings=Arr(Obj(Assets->Data(),TEXT("text")),TEXT("strings"));
    if(!Strings.IsValidIndex(Sid))return Out;
    for(const auto& V:Strings[Sid]->AsArray())
    {
        const int32 G=V->AsNumber();if(G==65535)break;
        if(G==65532){if(NameSid>=0)Out.Append(Tokens(NameSid,Depth+1));}
        else if(G==65531){if(SecondarySid>=0)Out.Append(Tokens(SecondarySid,Depth+1));}
        else if(G==65530){for(TCHAR C:FString::FromInt(NumberValue))if(C>=TEXT('0')&&C<=TEXT('9'))Out.Add(C-TEXT('0'));}
        else Out.Add(G==65533?65534:G);
    }
    return Out;
}
void FFd2DosTown::DrawString(FFd2IndexedCanvas& C,int32 Sid,int32 X,int32 Y,uint8 Color,int32 Width,bool Shadow)
{if(Sid>=0)Callbacks.DrawTokens(C,Tokens(Sid),X,Y,Width,Color,19,Shadow);}
void FFd2DosTown::DrawName(FFd2IndexedCanvas& C,const TCHAR* Table,int32 Id,int32 X,int32 Y,uint8 Color)
{
    if(FString(Table)==TEXT("items") && fd2::IsEasyPill(Id)){Callbacks.DrawTokens(C,Fd2DosEasyItems::Name(Id),X,Y,128,Color,19,false);return;}
    const auto R=Find(Assets->Data(),Table,TEXT("id"),Id);TArray<int32> Values;
    for(const auto& V:Arr(R,TEXT("name_glyphs")))Values.Add(V->AsNumber());
    Callbacks.DrawTokens(C,Values,X,Y,128,Color,19,false);
}
void FFd2DosTown::DrawNumber(FFd2IndexedCanvas& C,fd2::Number V,int32 X,int32 Y,int32 Bank,int32 Digits)
{Fd2DosNumbers::Draw(C,*Assets,V,X,Y,Bank,Digits,Game->IsEasy());}
void FFd2DosTown::DrawImage(FFd2IndexedCanvas& C,const FString& Key,int32 X,int32 Y,bool Mirror,int32 Color)
{if(const auto* I=Assets->Image(Key))C.Blit(*I,X,Y,false,Mirror,Color);}
void FFd2DosTown::DrawOuter(FFd2IndexedCanvas& C)
{
    if(bSkipTown){C.Clear(0);return;}
    C=Previous;
    if(const auto* Image=Assets->Image(Str(Backdrop,TEXT("image_key"))))
    for(int32 Y=0;Y<192&&Y<Image->Height;++Y)for(int32 X=0;X<312&&X<Image->Width;++X)
    {const int32 At=Y*Image->Width+X;if(Image->Coverage[At])C.Pixel(X+4,Y+4,Image->Indices[At]);}
    const auto& Points=Arr(Backdrop,TEXT("marker_positions"));
    if(const auto* U=PartyUnit(0))if(Points.IsValidIndex(TownOption))
    {const auto& A=Points[TownOption]->AsArray();if(A.Num()==2)DrawImage(C,FString::Printf(TEXT("icons/%04d"),U->form.value*12+Frame(4)),A[0]->AsNumber(),A[1]->AsNumber());}
    const auto P=Point(Town,TEXT("label_panel_position"));DrawImage(C,Str(Town,TEXT("label_panel")),P.X,P.Y);
    const auto T=Point(Town,TEXT("label_position"));DrawString(C,495+TownOption,T.X,T.Y,205,48);
}
void FFd2DosTown::DrawInterior(FFd2IndexedCanvas& C,bool Menu)
{
    if(!Interior){DrawOuter(C);return;}
    DrawImage(C,Str(Interior,TEXT("background_image_key")),0,0);
    const auto Money=Obj(Interior,TEXT("money_panel"));if(Money)
    {const auto P=Point(Money,TEXT("position")),N=Point(Money,TEXT("digits_position"));DrawImage(C,Str(Money,TEXT("image_key")),P.X,P.Y);DrawNumber(C,Game->State().gold,N.X,N.Y,31,8);}
    if(Menu)
    {
        const auto Box=Obj(Interior,TEXT("dialog_box"));const auto B=Point(Box,TEXT("position"));DrawImage(C,Str(Box,TEXT("image_key")),B.X,B.Y);
        const auto Text=Point(Interior,TEXT("dialog_text_position"));DrawString(C,MessageId,Text.X,Text.Y,205,296);
        for(const auto& V:Arr(Interior,TEXT("menu_buttons")))
        {auto O=V->AsObject();const auto P=Point(O,TEXT("position"));const bool Selected=Num(O,TEXT("id"))==MenuIndex&&Phase()/2;DrawImage(C,Str(O,Selected?TEXT("selected"):TEXT("normal")),P.X,P.Y);}
    }
    const auto Keeper=Obj(Interior,TEXT("keeper_portrait"));const auto KP=Point(Keeper,TEXT("position"));const auto& Frames=Arr(Keeper,TEXT("frames"));
    bool Mirror=false;if(Keeper)Keeper->TryGetBoolField(TEXT("mirrored"),Mirror);
    if(Frames.Num())DrawImage(C,Frames[0]->AsString(),KP.X,KP.Y,Mirror);
}
void FFd2DosTown::DrawList(FFd2IndexedCanvas& C)
{
    DrawInterior(C,false);const auto Panel=Obj(Interior,TEXT("list_panel"));const auto PP=Point(Panel,TEXT("position"),FIntPoint(5,112));
    DrawImage(C,Interior?Str(Panel,TEXT("image_key")):TEXT("dialog/box"),PP.X,PP.Y);
    const auto Common=Obj(Ui,TEXT("interior_common"));
    if(Page==EPage::SaveSlots)
    {
        if(!Callbacks.DrawSaveSlotTokens){ErrorText=TEXT("Save slots require the original shadow76/bg0 text renderer.");return;}
        const auto Slots=Callbacks.SaveSlots?Callbacks.SaveSlots():TArray<FFd2TownSaveSlot>();
        const auto Layout=Obj(Common,TEXT("save_slots"));const auto P=Point(Layout,TEXT("row_origin"),FIntPoint(10,119));
        const auto Text=[&](int32 Sid,int32 X,int32 Y,uint8 Color){Callbacks.DrawSaveSlotTokens(C,Tokens(Sid),X,Y,Color);};
        const int32 OldNumber=NumberValue;
        for(int32 I=0;I<4;++I)
        {const int32 SIdx=FirstVisible+I;NumberValue=SIdx+1;const uint8 Color=SIdx==Index?201:205;const int32 Y=P.Y+I*19;Text(549,P.X,Y,Color);
         if(Slots.IsValidIndex(SIdx)&&Slots[SIdx].Occupied)
         {const int32 Chapter=Slots[SIdx].Chapter-1;
          // Native early map0 slots retain their location, without SID514's empty caption.
          if(Chapter>0)Text(514+Chapter,40,Y,Color);
          Text(550+Chapter,130,Y,Color);}
         else Text(514,88,Y,Color);}
        NumberValue=OldNumber;return;
    }
    const bool ItemList=Page==EPage::Stock||Page==EPage::Inventory||Page==EPage::Exchange;
    const bool Single=Page==EPage::Revive||Page==EPage::Promote;
    const auto Layout=Obj(Common,ItemList?TEXT("stock_grid"):Single?TEXT("church_candidate_list"):TEXT("party_grid"));
    const int32 Cols=Num(Layout,TEXT("columns"),2),Rows=Num(Layout,TEXT("rows"),3),CW=Num(Layout,TEXT("column_advance"),0),RH=Num(Layout,TEXT("row_advance"),26);
    const auto Icon=Point(Layout,TEXT("icon_origin")),Name=Point(Layout,TEXT("name_origin"));
    for(int32 J=0;J<Cols*Rows&&FirstVisible+J<Choices.Num();++J)
    {
        const int32 Choice=Choices[FirstVisible+J],X=(J%Cols)*CW,Y=(J/Cols)*RH;const uint8 Color=FirstVisible+J==Index?201:205;
        if(ItemList)
        {
            int32 Id=Choice;if(Page!=EPage::Stock){const auto* U=PartyUnit(Page==EPage::Exchange?Recipient:Member);if(!U||Choice<0||Choice>=8)continue;Id=U->inventory[Choice].item.value;}
            const auto* It=Game->FindItem(fd2::ItemId(Id));if(!It)continue;
            const auto Kinds=Obj(Layout,TEXT("item_kind_icons"));DrawImage(C,Str(Kinds,It->type<21?TEXT("weapon"):It->type<32?TEXT("armor"):TEXT("other")),Icon.X+X,Icon.Y+Y);
            DrawName(C,TEXT("items"),Id,Name.X+X,Name.Y+Y,Color);
            const auto PN=Point(Layout,TEXT("price_number_origin")),PS=Point(Layout,TEXT("price_symbol_origin"));
            DrawImage(C,FString::Printf(TEXT("ui/%03d/015"),Num(Interior,TEXT("fdother_chunk"))),PS.X+X,PS.Y+Y);
            DrawNumber(C,Action==EAction::Sell?It->price*3/4:It->price,PN.X+X,PN.Y+Y,119,5);
            const auto SL=Point(Layout,TEXT("stat_label_origin")),SN=Point(Layout,TEXT("stat_number_origin"));
            int32 Label=-1,Value=0;if(It->type<21){Label=64;Value=It->attack;}else if(It->type<32){Label=65;Value=It->defense;}
            else if(It->effectKind==5){Label=66;Value=It->effectAmount;}else if(It->effectKind==11){Label=67;Value=It->effectAmount;}
            if(It->id.value==fd2::EasyExperiencePillId)Fd2DosNumbers::ExperienceItem(C,*Assets,SL.X+X,SL.Y+Y);
            else if(It->id.value==fd2::EasyRunningPillId)Fd2DosNumbers::RunningItem(C,*Assets,SL.X+X,SL.Y+Y);
            else if(Label>=0){DrawImage(C,FString::Printf(TEXT("ui/005/%03d"),Label),SL.X+X,SL.Y+Y);DrawNumber(C,Value,SN.X+X,SN.Y+Y,42,3);}
        }
        else if(const auto* U=PartyUnit(Choice))
        {
            if(const auto* Image=Assets->Image(FString::Printf(TEXT("icons/%04d"),U->form.value*12+Frame(4))))
                C.BlitSource(*Image,Icon.X+X,Icon.Y+Y,EFd2SourceBlit::Town);
            DrawName(C,TEXT("party"),U->sourceIdentityByte8,Name.X+X,Name.Y+Y,Color);
            if(Single)
            {const auto Race=Point(Layout,TEXT("race_origin")),Job=Point(Layout,TEXT("job_origin"));DrawString(C,140+U->race,Race.X, Race.Y+Y,Color,48,false);DrawString(C,150+U->job,Job.X,Job.Y+Y,Color,96,false);
             if(Page==EPage::Revive){int Cost=0;if(Story->SourceRuntime()->PartyRevivalCost(fd2::PartyIndex(Choice),Cost)){const auto P=Point(Layout,TEXT("price_number_origin"));DrawNumber(C,Cost,P.X,P.Y+Y,119,5);}}}
        }
    }
    if(FirstVisible>0){const auto A=Obj(Interior,TEXT("list_up_arrow"));auto P=Point(A,TEXT("position"));DrawImage(C,Str(A,Phase()/2?TEXT("selected"):TEXT("normal")),P.X,P.Y);}
    if(FirstVisible+Cols*Rows<Choices.Num()){const auto A=Obj(Interior,TEXT("list_down_arrow"));auto P=Point(A,TEXT("position"));DrawImage(C,Str(A,Phase()/2?TEXT("selected"):TEXT("normal")),P.X,P.Y);}
}
void FFd2DosTown::DrawDeployment(FFd2IndexedCanvas& C)
{
    C=Previous;const auto D=Obj(Ui,TEXT("deployment"));for(const auto& V:Arr(D,TEXT("panels"))){auto O=V->AsObject();auto P=Point(O,TEXT("position"));DrawImage(C,Str(O,TEXT("image_key")),P.X,P.Y);}
    // 0x28CE2 calls 0x15708 for selected persistent party index+1.
    if(const auto* U=PartyUnit(Index+1))DrawPartyHeader(C,*U);
    const auto Grid=Obj(D,TEXT("grid"));const auto Origin=Point(Grid,TEXT("origin"));int32 Chosen=0;
    // 0x28D34 draws the cursor first; selected unit images cover it afterward.
    const auto& Cursor=Arr(Ui,TEXT("cursor_images"));if(Cursor.Num())DrawImage(C,Cursor[0]->AsString(),23+(Index%10)*28,104+(Index/10)*30);
    for(int32 I=0;I<DeploymentSelected.Num();++I)
    {const auto* U=PartyUnit(I+1);if(!U)continue;Chosen+=DeploymentSelected[I]?1:0;
     const int32 X=Origin.X+(I%10)*28,Y=Origin.Y+(I/10)*30+(DeploymentSelected[I]?3:0);
     if(const auto* Image=Assets->Image(FString::Printf(TEXT("icons/%04d"),U->form.value*12+Frame())))
         C.Blit(*Image,X,Y,!DeploymentSelected[I]);}
    const auto Counts=Obj(D,TEXT("count_positions"));auto G=Point(Counts,TEXT("goal")),R=Point(Counts,TEXT("remaining"));
    DrawNumber(C,DeploymentCount,G.X,G.Y,31,2);DrawNumber(C,DeploymentCount-Chosen,R.X,R.Y,42,2);
}
void FFd2DosTown::DrawBar(FFd2IndexedCanvas& C,int32 X,int32 Y,fd2::Number V,fd2::Number Maximum,int32 Bank)
{
    if(Maximum==0)return;
    const int32 Count=Fd2DosNumbers::BarPixels(V,Maximum);
    if(Count>0)
    {
        DrawImage(C,FString::Printf(TEXT("ui/005/%03d"),Bank),X,Y);
        for(int32 I=1;I<Count;++I)DrawImage(C,FString::Printf(TEXT("ui/005/%03d"),Bank+1),X+I,Y);
        DrawImage(C,FString::Printf(TEXT("ui/005/%03d"),Bank+2),X+Count,Y);
    }
    else
    {for(int32 I=1;I<=101;++I)DrawImage(C,TEXT("ui/005/029"),X+I,Y);DrawImage(C,TEXT("ui/005/030"),X+102,Y);}
}
void FFd2DosTown::DrawPartyHeader(FFd2IndexedCanvas& C,const fd2::Unit& Unit)
{
    const auto* U=&Unit;
    const auto Info=Obj(Ui,TEXT("party_information"));
    auto P=Point(Info,TEXT("name_position"));DrawString(C,U->sourceIdentityByte8+1,P.X,P.Y,205,112);
    P=Point(Info,TEXT("race_position"));DrawString(C,140+U->race,P.X,P.Y,205,40);
    P=Point(Info,TEXT("job_position"));DrawString(C,150+U->job,P.X,P.Y,205,64);
    auto B=Obj(Info,TEXT("hp_bar"));P=Point(B,TEXT("position"));DrawBar(C,P.X,P.Y,U->hp,U->maxHp,Num(B,TEXT("bank")));
    B=Obj(Info,TEXT("mp_bar"));P=Point(B,TEXT("position"));DrawBar(C,P.X,P.Y,U->mp,U->maxMp,Num(B,TEXT("bank")));
    if(!Game->IsEasy()){
    P=Point(Info,TEXT("hp_current"));DrawNumber(C,U->hp,P.X,P.Y,U->hp==U->maxHp?31:42,3);
    P=Point(Info,TEXT("hp_maximum"));DrawNumber(C,U->maxHp,P.X,P.Y,31,3);
    P=Point(Info,TEXT("mp_current"));DrawNumber(C,U->mp,P.X,P.Y,U->mp==U->maxMp?31:42,3);
    P=Point(Info,TEXT("mp_maximum"));DrawNumber(C,U->maxMp,P.X,P.Y,31,3);
    const auto N=Obj(Info,TEXT("numbers"));
    const auto Number=[&](const TCHAR* Key,fd2::Number V,int32 Digits,int32 Bank=42){auto At=Point(N,Key);DrawNumber(C,V,At.X,At.Y,Bank,Digits);};
    Number(TEXT("level"),U->level,2);Number(TEXT("experience"),U->experience,2);Number(TEXT("move"),U->move,2);
    Number(TEXT("base_dexterity"),U->baseDexterity,3);Number(TEXT("attack"),U->attack,3,U->status[0]?119:42);
    Number(TEXT("defense"),U->defense,3,U->status[1]?119:42);Number(TEXT("hit"),U->hit,3,U->status[2]?119:42);Number(TEXT("evade"),U->evade,3,U->status[2]?119:42);
    }
    if(Game->IsEasy())Fd2DosNumbers::PartyHeader(C,*Assets,*U);
    B=Obj(Info,TEXT("camp_icon"));P=Point(B,TEXT("position"));DrawImage(C,Str(B,U->camp==fd2::Camp::Enemy?TEXT("raw_camp0"):TEXT("raw_camp_nonzero")),P.X,P.Y);
    B=Obj(Info,TEXT("status_icons"));P=Point(B,TEXT("origin"));const auto& StatusImages=Arr(B,TEXT("images"));
    for(int32 I=0;I<3&&I<StatusImages.Num();++I)if(U->status[I+3])DrawImage(C,StatusImages[I]->AsString(),P.X+I*Num(B,TEXT("advance")),P.Y);
}
void FFd2DosTown::DrawPartyInfo(FFd2IndexedCanvas& C,bool Spells)
{
    DrawInterior(C,false);const auto* U=PartyUnit(Member);if(!U)return;
    const auto Info=Obj(Ui,TEXT("party_information"));
    for(const auto& V:Arr(Info,TEXT("panels")))
    {const auto O=V->AsObject();const auto P=Point(O,TEXT("position"));DrawImage(C,Str(O,TEXT("image_key")),P.X,P.Y);}
    const auto P=Point(Info,TEXT("portrait_position"));DrawImage(C,FString::Printf(TEXT("portraits/%03d/0"),U->form.value),P.X,P.Y);
    DrawPartyHeader(C,*U);
    if(Page==EPage::InfoStats){Fd2DosNumbers::Details(C,*Assets,*U);return;}
    const auto Grid=Obj(Info,Spells?TEXT("spells"):TEXT("inventory"));
    const auto Name=Point(Grid,TEXT("name_origin")),Icon=Point(Grid,TEXT("icon_origin")),Label=Point(Grid,Spells?TEXT("cost_label_origin"):TEXT("stat_label_origin")),Value=Point(Grid,Spells?TEXT("cost_number_origin"):TEXT("stat_number_origin"));
    int32 Row=0;
    if(Spells)
    {
        // 0x199B1 reads the five source bytes in ascending bit order.
        for(int32 Id=0;Id<40;++Id)if((U->spellMask>>Id)&1)
        {const auto* S=Game->FindSpell(fd2::SpellId(Id));if(!S)continue;
         const int32 X=(Row/4)*Num(Grid,TEXT("column_advance")),Y=(Row%4)*Num(Grid,TEXT("row_advance"));
         DrawString(C,441+Id,Name.X+X,Name.Y+Y,205,96);DrawImage(C,Str(Grid,TEXT("cost_label_key")),Label.X+X,Label.Y+Y);
         DrawNumber(C,S->mpCost,Value.X+X,Value.Y+Y,42,2);++Row;}
    }
    else for(const auto& Slot:U->inventory)if(!Slot.Empty())
    {
        const auto* It=Game->FindItem(Slot.item);if(!It)continue;
        const int32 X=(Row/4)*Num(Grid,TEXT("column_advance")),Y=(Row%4)*Num(Grid,TEXT("row_advance"));
        const int32 Kind=It->type<21?59:It->type<32?60:61;
        DrawImage(C,FString::Printf(TEXT("ui/005/%03d"),Kind+((Slot.flags&0x40)?3:0)),Icon.X+X,Icon.Y+Y);
        DrawString(C,181+It->id.value,Name.X+X,Name.Y+Y,205,128);
        int32 Stat=-1,Amount=0;if(It->type<21){Stat=64;Amount=It->attack;}else if(It->type<32){Stat=65;Amount=It->defense;}
        else if(It->type==32&&It->effectKind==5){Stat=66;Amount=It->effectAmount;}else if(It->type==32&&It->effectKind==11){Stat=67;Amount=It->effectAmount;}
        if(It->id.value==fd2::EasyExperiencePillId)Fd2DosNumbers::ExperienceItem(C,*Assets,Label.X+X,Label.Y+Y);
            else if(It->id.value==fd2::EasyRunningPillId)Fd2DosNumbers::RunningItem(C,*Assets,Label.X+X,Label.Y+Y);
        else if(Stat>=0){DrawImage(C,FString::Printf(TEXT("ui/005/%03d"),Stat),Label.X+X,Label.Y+Y);DrawNumber(C,Amount,Value.X+X,Value.Y+Y,42,3);}
        else DrawImage(C,TEXT("ui/005/041"),Label.X+X,Label.Y+Y);++Row;
    }
}
void FFd2DosTown::DrawPrompt(FFd2IndexedCanvas& C,bool Confirmation,bool ShowWaitArrow)
{
    //28953 closes the deployment panels before validation and658. Keep the
    //saved town/black baseline; the old checkbox positions no longer name it.
    if(bDeploymentCommitted)C=Previous;
    else if(ReturnPage==EPage::Deploy)DrawDeployment(C);else if(Interior)DrawInterior(C,false);else DrawOuter(C);
    DrawImage(C,TEXT("dialog/box"),5,112);
    int32 X=95,Width=208;
    if(Interior){X=12;Width=296;}
    else {DrawImage(C,TEXT("portraits/075/0"),8,115,true);if(bSkipTown&&ConfirmAction==EAction::SkipSave)X=100;}
    if(ExitAt>=0.){DrawString(C,Num(Interior,TEXT("exit_prompt_string_id")),X,119,205,Width);DrawString(C,MessageId,X,138,205,Width);}
    else DrawString(C,MessageId,X,119,205,Width);
    if(Confirmation)for(const auto& V:Arr(Obj(Ui,TEXT("confirmation")),TEXT("options")))
    {auto O=V->AsObject();auto P=Point(O,TEXT("position"));DrawImage(C,Str(O,Num(O,TEXT("id"))==ConfirmationIndex&&Phase()/2?TEXT("selected"):TEXT("normal")),P.X,P.Y);}
    else if(ShowWaitArrow&&ExitAt<0.&&MessageId!=660&&MessageId!=588&&MessageId!=591)
    {const auto A=Obj(Obj(Ui,TEXT("dialogue")),TEXT("wait_arrow"));const auto& F=Arr(A,TEXT("frames"));if(F.Num()==2)DrawImage(C,F[(static_cast<int64>(Time*BiosHz)/6)%2]->AsString(),143,181);}
}
void FFd2DosTown::Render(FFd2IndexedCanvas& C)
{
    if(!bActive)return;
    if(PromotionActive||PromotionFlow!=EPromotionFlow::None){C=PromotionCanvas;return;}
    if(PromotionConfirmationReady&&Page==EPage::Confirm){C=PromotionCanvas;return;}
    if(CashActive){C=CashCanvas;return;}
    if(RevivalActive){C=RevivalCanvas;return;}
    if(Page==EPage::Outer)DrawOuter(C);else if(Page==EPage::Interior)DrawInterior(C,true);
    else if(Page==EPage::Deploy)DrawDeployment(C);else if(Page==EPage::Confirm||Page==EPage::Message)DrawPrompt(C,Page==EPage::Confirm);
    else if(Page==EPage::External){if(Interior)DrawInterior(C,true);else DrawOuter(C);}
    else if(Page==EPage::InfoStats||Page==EPage::InfoItems||Page==EPage::InfoSpells)DrawPartyInfo(C,Page==EPage::InfoSpells);
    else DrawList(C);
}
TSharedPtr<FJsonObject> FFd2DosTown::StateJson() const
{
    auto O=MakeShared<FJsonObject>();O->SetBoolField(TEXT("active"),bActive);O->SetNumberField(TEXT("page"),static_cast<int32>(Page));
    O->SetNumberField(TEXT("source_chapter_index"),SourceChapterIndex);
    O->SetBoolField(TEXT("deployment_order_committed"),bDeploymentCommitted);
    O->SetNumberField(TEXT("deployment_goal"),DeploymentCount);
    O->SetNumberField(TEXT("town_option"),TownOption);O->SetNumberField(TEXT("menu_index"),MenuIndex);O->SetNumberField(TEXT("selection"),Index);
    O->SetNumberField(TEXT("party_index"),Member);O->SetNumberField(TEXT("inventory_slot"),InventorySlot);O->SetNumberField(TEXT("item_id"),ItemId);
    O->SetBoolField(TEXT("revival_active"),RevivalActive);O->SetNumberField(TEXT("presentation_revision"),VisualRevision);
    O->SetNumberField(TEXT("revival_stage"),static_cast<int32>(RevivalStage));O->SetNumberField(TEXT("revival_index"),RevivalIndex);
    O->SetNumberField(TEXT("revival_elapsed_seconds"),RevivalElapsed);O->SetNumberField(TEXT("revival_remaining_seconds"),RevivalRemaining);
    O->SetNumberField(TEXT("revival_frames"),RevivalFrameCount);O->SetNumberField(TEXT("revival_palette_writes"),RevivalPaletteWrites);
    O->SetBoolField(TEXT("cash_active"),CashActive);O->SetNumberField(TEXT("cash_elapsed_seconds"),CashElapsed);
    O->SetNumberField(TEXT("cash_remaining_seconds"),CashRemaining);O->SetNumberField(TEXT("cash_subframe"),CashSubframe);
    O->SetNumberField(TEXT("cash_frames"),CashFrameCount);O->SetNumberField(TEXT("cash_draws"),CashDrawCount);
    O->SetNumberField(TEXT("promotion_flow"),static_cast<int32>(PromotionFlow));O->SetNumberField(TEXT("promotion_string"),PromotionString);
    O->SetNumberField(TEXT("promotion_text_calls"),PromotionTextCalls);O->SetNumberField(TEXT("promotion_scroll_calls"),PromotionScrollCalls);
    O->SetNumberField(TEXT("promotion_restore_copies"),PromotionRestoreCopies);O->SetNumberField(TEXT("promotion_continuation_seconds"),PromotionCursorSeconds);
    O->SetBoolField(TEXT("promotion_active"),PromotionActive);O->SetNumberField(TEXT("promotion_stage"),static_cast<int32>(PromotionStage));
    O->SetNumberField(TEXT("promotion_index"),PromotionIndex);O->SetNumberField(TEXT("promotion_frame"),PromotionFrame);
    O->SetNumberField(TEXT("promotion_elapsed_seconds"),PromotionElapsed);O->SetNumberField(TEXT("promotion_remaining_seconds"),PromotionRemaining);
    O->SetNumberField(TEXT("promotion_draws"),PromotionDrawCount);O->SetNumberField(TEXT("promotion_palette_writes"),PromotionPaletteWrites);
    O->SetNumberField(TEXT("request_count"),Requests.Num());O->SetStringField(TEXT("error"),ErrorText);
    if(!bActive||!Game||!Assets)return O;
    // Read-only presentation of the original town's current choices. The new
    // renderer never builds its own stock, eligibility, prices or transactions.
    static const TCHAR* Interiors[]={TEXT("tavern"),TEXT("weapon"),TEXT(""),TEXT("item"),TEXT("church"),TEXT("secret")};
    O->SetStringField(TEXT("interior"),Interior&&TownOption>=0&&TownOption<6?Interiors[TownOption]:TEXT(""));
    O->SetNumberField(TEXT("town_type"),Num(Shop,TEXT("town_type"),-1));
    O->SetBoolField(TEXT("skip_town"),bSkipTown);O->SetNumberField(TEXT("first_visible"),FirstVisible);
    O->SetNumberField(TEXT("return_page"),static_cast<int32>(ReturnPage));
    O->SetNumberField(TEXT("action"),static_cast<int32>(Action));O->SetNumberField(TEXT("confirmation_index"),ConfirmationIndex);
    O->SetBoolField(TEXT("selling"),Action==EAction::Sell);O->SetBoolField(TEXT("saving"),Action==EAction::Save);
    O->SetNumberField(TEXT("message_id"),MessageId);O->SetNumberField(TEXT("time"),Time);
    O->SetStringField(TEXT("gold_exact"),FString::Printf(TEXT("%lld"),static_cast<long long>(Game->State().gold)));
    auto Text=[&](int32 Sid){TArray<TSharedPtr<FJsonValue>> A;for(int32 T:Tokens(Sid))A.Add(MakeShared<FJsonValueNumber>(T));return A;};
    O->SetArrayField(TEXT("message_tokens"),Text(MessageId));
    O->SetArrayField(TEXT("exit_prompt_tokens"),ExitAt>=0.?Text(Num(Interior,TEXT("exit_prompt_string_id"))):TArray<TSharedPtr<FJsonValue>>());
    O->SetBoolField(TEXT("wait_arrow"),Page==EPage::Message&&ExitAt<0.&&MessageId!=660&&MessageId!=588&&MessageId!=591);
    TArray<TSharedPtr<FJsonValue>> Buttons;
    for(const auto& V:Arr(Interior,TEXT("menu_buttons")))Buttons.Add(MakeShared<FJsonValueString>(Str(V->AsObject(),TEXT("action"))));
    O->SetArrayField(TEXT("buttons"),Buttons);
    O->SetArrayField(TEXT("marker_positions"),Arr(Backdrop,TEXT("marker_positions")));
    O->SetNumberField(TEXT("confirm_action"),static_cast<int32>(ConfirmAction));
    O->SetNumberField(TEXT("recipient"),Recipient);
    O->SetBoolField(TEXT("presentation_active"),PresentationActive());
    const bool ExternalPromotionText=(PromotionFlow!=EPromotionFlow::None&&PromotionFlow!=EPromotionFlow::Visual)||PromotionConfirmationReady;
    O->SetBoolField(TEXT("promotion_text_active"),ExternalPromotionText);
    if(ExternalPromotionText)
    {
        const auto& View=Story->Presentation();auto External=MakeShared<FJsonObject>();
        External->SetNumberField(TEXT("portrait"),View.SpeakerPortrait);External->SetBoolField(TEXT("printing"),View.TextPrinting);
        External->SetBoolField(TEXT("waiting"),View.AwaitingConfirmation);External->SetBoolField(TEXT("wait_arrow"),View.WaitArrow);
        External->SetNumberField(TEXT("entry"),View.TextEntry);External->SetNumberField(TEXT("calls"),PromotionTextCalls);
        TArray<TSharedPtr<FJsonValue>> Lines;
        auto AddLine=[&](const TArray<int32>& Tokens){TArray<TSharedPtr<FJsonValue>> Values;for(int32 V:Tokens)Values.Add(MakeShared<FJsonValueNumber>(V));Lines.Add(MakeShared<FJsonValueArray>(Values));};
        for(const auto& Line:PromotionTextHistory)AddLine(Line);AddLine(View.CurrentTextTokens);
        External->SetArrayField(TEXT("lines"),Lines);O->SetObjectField(TEXT("promotion_text"),External);
    }
    if(const auto* Context=Story->SourceRuntime())if(Context->State().pendingPartyPromotion)
    {
        const auto& Pending=*Context->State().pendingPartyPromotion;auto P=MakeShared<FJsonObject>();
        P->SetNumberField(TEXT("member"),Pending.member.value);P->SetNumberField(TEXT("old_form"),Pending.originalForm.value);
        P->SetNumberField(TEXT("new_form"),Pending.targetForm.value);P->SetNumberField(TEXT("old_job"),Pending.originalJob);
        P->SetNumberField(TEXT("new_job"),Pending.targetJob);P->SetNumberField(TEXT("stage"),static_cast<int32>(Pending.stage));
        P->SetNumberField(TEXT("consumed_item"),Pending.consumedItem.value);P->SetNumberField(TEXT("consumed_slot"),Pending.consumedInventory);
        if(Pending.receipt)
        {auto Receipt=MakeShared<FJsonObject>();const auto& V=*Pending.receipt;
         Receipt->SetNumberField(TEXT("index"),V.index);Receipt->SetNumberField(TEXT("gain"),V.gain);Receipt->SetNumberField(TEXT("sid"),V.sid);
         Receipt->SetNumberField(TEXT("before"),V.before);Receipt->SetNumberField(TEXT("offset"),V.wordOffset);P->SetObjectField(TEXT("receipt"),Receipt);}
        O->SetObjectField(TEXT("promotion_pending"),P);
        if(PromotionActive)
        {P->SetNumberField(TEXT("started"),PromotionStarted);P->SetNumberField(TEXT("duration"),Fd2TownSourceClock::Promotion(PromotionStarted));
         P->SetNumberField(TEXT("elapsed"),PromotionElapsed);O->SetObjectField(TEXT("promotion_ceremony"),P);}
    }
    if(CashRevivalTransaction||RevivalActive)
    {
        auto Ceremony=MakeShared<FJsonObject>();
        Ceremony->SetNumberField(TEXT("started"),CashStarted);
        Ceremony->SetNumberField(TEXT("cash_duration"),CashDuration);
        Ceremony->SetNumberField(TEXT("duration"),CashDuration+Fd2TownSourceClock::Revival(CashStarted+CashDuration));
        Ceremony->SetNumberField(TEXT("elapsed"),CashRevivalTransaction?CashElapsed:CashDuration+RevivalElapsed);
        O->SetObjectField(TEXT("revival_ceremony"),Ceremony);
    }
    auto ItemRow=[&](int32 Id,bool Equipped)
    {
        auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("id"),Id);R->SetBoolField(TEXT("equipped"),Equipped);
        R->SetArrayField(TEXT("name_tokens"),Text(181+Id));
        if(const auto* It=Game->FindItem(fd2::ItemId(Id)))
        {
            const fd2::Number Price=Action==EAction::Sell?It->price*3/4:It->price;
            R->SetNumberField(TEXT("price"),Price);R->SetStringField(TEXT("price_exact"),FString::Printf(TEXT("%lld"),static_cast<long long>(Price)));
            R->SetStringField(TEXT("kind"),It->type<21?TEXT("weapon"):It->type<32?TEXT("armor"):TEXT("item"));
            FString Stat;int32 Amount=0;
            if(It->type<21){Stat=TEXT("+AP");Amount=It->attack;}else if(It->type<32){Stat=TEXT("+DP");Amount=It->defense;}
            else if(It->effectKind==5){Stat=TEXT("+HP");Amount=It->effectAmount;}else if(It->effectKind==11){Stat=TEXT("+MP");Amount=It->effectAmount;}
            R->SetStringField(TEXT("stat"),Stat);R->SetNumberField(TEXT("amount"),Amount);
        }
        return R;
    };
    // Read-only mandatory badges. Original CommitDeploymentSelection remains
    // the only owner of validation and party reordering.
    TSet<int32> Required;
    for(const auto& V:Arr(Obj(Ui,TEXT("deployment")),TEXT("required_member_checks")))
    {
        const auto R=V->AsObject();bool Applies=Num(R,TEXT("chapter_index"),-1)==SourceChapterIndex;
        for(const auto& Chapter:Arr(R,TEXT("chapter_index")))Applies|=Chapter->AsNumber()==SourceChapterIndex;
        if(R->HasField(TEXT("chapter_index_min")))Applies|=SourceChapterIndex>=Num(R,TEXT("chapter_index_min"));
        if(!Applies)continue;
        if(R->HasTypedField<EJson::Number>(TEXT("source_identity")))Required.Add(Num(R,TEXT("source_identity")));
        for(const auto& Identity:Arr(R,TEXT("source_identity")))Required.Add(Identity->AsNumber());
    }
    TArray<TSharedPtr<FJsonValue>> Party;
    for(int32 I=0;I<static_cast<int32>(Game->State().party.size());++I)
    {
        const auto& U=Game->State().party[I];auto P=MakeShared<FJsonObject>();
        P->SetNumberField(TEXT("index"),I);P->SetNumberField(TEXT("identity"),U.sourceIdentityByte8);
        P->SetNumberField(TEXT("form"),U.form.value);P->SetNumberField(TEXT("name_sid"),U.sourceIdentityByte8+1);
        P->SetNumberField(TEXT("race_sid"),140+U.race);P->SetNumberField(TEXT("job_sid"),150+U.job);P->SetBoolField(TEXT("alive"),!U.dead);
        auto Exact=MakeShared<FJsonObject>();
        for(const auto& N:std::initializer_list<std::pair<const TCHAR*,fd2::Number>>{
            {TEXT("hp"),U.hp},{TEXT("max_hp"),U.maxHp},{TEXT("mp"),U.mp},{TEXT("max_mp"),U.maxMp},
            {TEXT("level"),U.level},{TEXT("experience"),U.experience},{TEXT("attack"),U.attack},{TEXT("defense"),U.defense},
            {TEXT("move"),U.move},{TEXT("dexterity"),U.baseDexterity},{TEXT("hit"),U.hit},{TEXT("evade"),U.evade}})
        {P->SetNumberField(N.first,N.second);Exact->SetStringField(N.first,FString::Printf(TEXT("%lld"),static_cast<long long>(N.second)));}
        P->SetObjectField(TEXT("exact_numbers"),Exact);
        TArray<TSharedPtr<FJsonValue>> Inventory,Spells,Status;
        for(int32 J=0;J<8;++J)if(!U.inventory[J].Empty())
        {auto R=ItemRow(U.inventory[J].item.value,U.inventory[J].Equipped());R->SetNumberField(TEXT("slot"),J);Inventory.Add(MakeShared<FJsonValueObject>(R));}
        for(int32 J=0;J<36;++J)if((U.spellMask>>J)&1)if(const auto* S=Game->FindSpell(fd2::SpellId(J)))
        {auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("id"),J);R->SetNumberField(TEXT("mp_cost"),S->mpCost);Spells.Add(MakeShared<FJsonValueObject>(R));}
        for(int V:U.status)Status.Add(MakeShared<FJsonValueNumber>(V));
        P->SetArrayField(TEXT("inventory"),Inventory);P->SetArrayField(TEXT("spells"),Spells);P->SetArrayField(TEXT("status"),Status);
        P->SetBoolField(TEXT("deployed"),I==0||(DeploymentSelected.IsValidIndex(I-1)&&DeploymentSelected[I-1]));
        P->SetBoolField(TEXT("deployment_required"),I>0&&Required.Contains(U.sourceIdentityByte8));
        Party.Add(MakeShared<FJsonValueObject>(P));
    }
    O->SetArrayField(TEXT("party"),Party);
    TArray<TSharedPtr<FJsonValue>> Rows;
    const bool Items=Page==EPage::Stock||Page==EPage::Inventory||Page==EPage::Exchange;
    for(int32 I=0;I<Choices.Num();++I)
    {
        const int32 Choice=Choices[I];auto R=MakeShared<FJsonObject>();
        if(Items)
        {
            int32 Id=Choice;bool Equipped=false;
            if(Page!=EPage::Stock)
            {const auto* U=PartyUnit(Page==EPage::Exchange?Recipient:Member);if(!U||Choice<0||Choice>=8)continue;
             Id=U->inventory[Choice].item.value;Equipped=U->inventory[Choice].Equipped();}
            R=ItemRow(Id,Equipped);
        }
        else
        {
            R->SetNumberField(TEXT("party_index"),Choice);
            if(Page==EPage::Promote)
            {fd2::ResourceIndex Target;if(ResolvePromotionTarget(Choice,Target))R->SetNumberField(TEXT("promotion_target_form"),Target.value);}
            if(Page==EPage::Revive)
            {int Cost=0;if(Story->SourceRuntime()->PartyRevivalCost(fd2::PartyIndex(Choice),Cost))R->SetNumberField(TEXT("revival_cost"),Cost);}
        }
        R->SetNumberField(TEXT("index"),I);R->SetNumberField(TEXT("choice"),Choice);Rows.Add(MakeShared<FJsonValueObject>(R));
    }
    O->SetArrayField(TEXT("rows"),Rows);
    return O;
}
