// Ввод: Enhanced Input -> кадр ввода (битовая маска Fc::EInput).
// Input Action и Mapping Context создаются в C++ при старте — ассеты в редакторе делать не нужно.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "FightPlayerController.generated.h"

class UInputAction;
class UInputMappingContext;

UCLASS()
class FIGHTGAME_API AFightPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	AFightPlayerController();

	/** Раскладка по умолчанию из раздела 7 ТЗ. */
	void SetupFightInput(bool bKeyboard, bool bGamepad);

	/** Сырой кадр ввода: экранные направления + кнопки. Макросы 1+2 и 3+4 уже раскрыты. */
	uint32 PollInputMask() const;

	/** Когда движок получил последнее нажатие клавиши или кнопки (для замера задержки ввода). */
	virtual bool InputKey(const FInputKeyEventArgs& Params) override;
	double LastPressSeconds = 0.0;

private:
	enum EAction { A_Up, A_Down, A_Left, A_Right, A_1, A_2, A_3, A_4, A_K, A_12, A_34, A_Num };

	UPROPERTY(Transient)
	TObjectPtr<UInputMappingContext> FightContext;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInputAction>> FightActions;
};
