// Экран тренировки на Slate: полосы здоровья, кадр приёма, фреймдата последнего приёма.
// Slate, а не Canvas: шрифт по умолчанию умеет кириллицу, и не нужен ни один .uasset.
#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class AFightGameMode;

class SFightTrainingHud : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFightTrainingHud) {}
		SLATE_ARGUMENT(TWeakObjectPtr<AFightGameMode>, GameMode)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TSharedRef<SWidget> MakePlayerPanel(int32 Player);

	TWeakObjectPtr<AFightGameMode> GameMode;
};
