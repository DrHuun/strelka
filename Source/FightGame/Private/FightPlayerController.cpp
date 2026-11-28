#include "FightPlayerController.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Engine/LocalPlayer.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "HAL/PlatformTime.h"
#include "FcSim.h"

AFightPlayerController::AFightPlayerController()
{
	bAutoManageActiveCameraTarget = false; // камерой управляет режим игры
	bShowMouseCursor = false;
}

void AFightPlayerController::SetupFightInput(bool bKeyboard, bool bGamepad)
{
	ULocalPlayer* LocalPlayer = GetLocalPlayer();
	UEnhancedInputLocalPlayerSubsystem* Subsystem = LocalPlayer ? LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
	if (!Subsystem) return;

	static const TCHAR* Names[A_Num] = {
		TEXT("IA_Up"), TEXT("IA_Down"), TEXT("IA_Left"), TEXT("IA_Right"),
		TEXT("IA_1"), TEXT("IA_2"), TEXT("IA_3"), TEXT("IA_4"), TEXT("IA_K"), TEXT("IA_1plus2"), TEXT("IA_3plus4") };

	FightActions.Reset();
	for (int32 I = 0; I < A_Num; ++I)
	{
		UInputAction* Action = NewObject<UInputAction>(this, Names[I]);
		Action->ValueType = EInputActionValueType::Boolean;
		FightActions.Add(Action);
	}

	if (FightContext) Subsystem->RemoveMappingContext(FightContext);
	FightContext = NewObject<UInputMappingContext>(this, TEXT("IMC_Fight"));

	auto Map = [this](EAction Action, const FKey& Key) { FightContext->MapKey(FightActions[Action], Key); };

	if (bKeyboard)
	{
		Map(A_Up, EKeys::W);    Map(A_Down, EKeys::S);  Map(A_Left, EKeys::A);  Map(A_Right, EKeys::D);
		Map(A_1, EKeys::U);     Map(A_2, EKeys::I);     Map(A_3, EKeys::J);     Map(A_4, EKeys::K);
		Map(A_K, EKeys::O);     Map(A_12, EKeys::Y);    Map(A_34, EKeys::H);
	}
	if (bGamepad)
	{
		// крестовина и левый стик
		Map(A_Up, EKeys::Gamepad_DPad_Up);       Map(A_Up, EKeys::Gamepad_LeftStick_Up);
		Map(A_Down, EKeys::Gamepad_DPad_Down);   Map(A_Down, EKeys::Gamepad_LeftStick_Down);
		Map(A_Left, EKeys::Gamepad_DPad_Left);   Map(A_Left, EKeys::Gamepad_LeftStick_Left);
		Map(A_Right, EKeys::Gamepad_DPad_Right); Map(A_Right, EKeys::Gamepad_LeftStick_Right);
		// Xbox: X Y A B / PlayStation: квадрат, треугольник, крест, круг
		Map(A_1, EKeys::Gamepad_FaceButton_Left);
		Map(A_2, EKeys::Gamepad_FaceButton_Top);
		Map(A_3, EKeys::Gamepad_FaceButton_Bottom);
		Map(A_4, EKeys::Gamepad_FaceButton_Right);
		Map(A_K, EKeys::Gamepad_RightShoulder);   // RB / R1
		Map(A_12, EKeys::Gamepad_LeftShoulder);   // LB / L1
		Map(A_34, EKeys::Gamepad_RightTrigger);   // RT / R2
	}

	Subsystem->AddMappingContext(FightContext, 0);
}

bool AFightPlayerController::InputKey(const FInputKeyEventArgs& Params)
{
	if (Params.Event == IE_Pressed) LastPressSeconds = FPlatformTime::Seconds();
	return Super::InputKey(Params);
}

uint32 AFightPlayerController::PollInputMask() const
{
	const UEnhancedPlayerInput* Input = Cast<UEnhancedPlayerInput>(PlayerInput);
	if (!Input || FightActions.Num() != A_Num) return 0;

	auto Down = [this, Input](EAction Action) { return Input->GetActionValue(FightActions[Action]).Get<bool>(); };

	uint32 Mask = 0;
	if (Down(A_Up)) Mask |= Fc::In_Up;
	if (Down(A_Down)) Mask |= Fc::In_Down;
	if (Down(A_Left)) Mask |= Fc::In_Left;
	if (Down(A_Right)) Mask |= Fc::In_Right;
	if (Down(A_1)) Mask |= Fc::In_1;
	if (Down(A_2)) Mask |= Fc::In_2;
	if (Down(A_3)) Mask |= Fc::In_3;
	if (Down(A_4)) Mask |= Fc::In_4;
	if (Down(A_K)) Mask |= Fc::In_K;
	if (Down(A_12)) Mask |= Fc::In_1 | Fc::In_2;
	if (Down(A_34)) Mask |= Fc::In_3 | Fc::In_4;
	return Mask;
}
