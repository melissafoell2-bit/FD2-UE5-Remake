#include "PrologueController.h"
#include "StoryDirector.h"
#include "EngineUtils.h"

APrologueController::APrologueController()
{
	bShowMouseCursor = true;
}

void APrologueController::BeginPlay()
{
	Super::BeginPlay();
	FInputModeGameOnly Mode;
	Mode.SetConsumeCaptureMouseDown(false);
	SetInputMode(Mode);
}

void APrologueController::SetupInputComponent()
{
	Super::SetupInputComponent();
	for (const FKey& Key : {EKeys::LeftMouseButton, EKeys::Enter, EKeys::SpaceBar, EKeys::Gamepad_FaceButton_Bottom})
	{
		InputComponent->BindKey(Key, IE_Pressed, this, &APrologueController::OnAdvance);
	}
	InputComponent->BindKey(EKeys::LeftControl, IE_Pressed, this, &APrologueController::OnFastOn);
	InputComponent->BindKey(EKeys::LeftControl, IE_Released, this, &APrologueController::OnFastOff);
}

AStoryDirector* APrologueController::Director() const
{
	TActorIterator<AStoryDirector> It(GetWorld());
	return It ? *It : nullptr;
}

void APrologueController::OnAdvance()
{
	if (AStoryDirector* D = Director()) D->Advance();
}

void APrologueController::OnFastOn()
{
	if (AStoryDirector* D = Director()) D->SetFast(true);
}

void APrologueController::OnFastOff()
{
	if (AStoryDirector* D = Director()) D->SetFast(false);
}
