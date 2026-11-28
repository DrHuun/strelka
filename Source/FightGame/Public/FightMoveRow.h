// Строки DataTable с приёмами. Одна строка = один приём (шаблон из приложения А ТЗ).
// Источник — Content/Data/*.csv; таблица создаётся из CSV при старте, .uasset не нужен.
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "FightMoveRow.generated.h"

USTRUCT()
struct FFightMoveRow : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Card") FString Fighter;
	UPROPERTY(EditAnywhere, Category = "Card") FString Name;
	/** Нотация Tekken: 1 / d/f+2 / 1+3 / "1,2" (для продолжения связки берётся часть после последней запятой). */
	UPROPERTY(EditAnywhere, Category = "Card") FString Input;
	/** Id приёма, из которого это продолжение связки. Пусто — корневой приём. */
	UPROPERTY(EditAnywhere, Category = "Card") FString Parent;
	/** high / mid / low / throw */
	UPROPERTY(EditAnywhere, Category = "Card") FString Level;
	UPROPERTY(EditAnywhere, Category = "Card") int32 Damage = 0;

	UPROPERTY(EditAnywhere, Category = "Frames") int32 Startup = 0;
	UPROPERTY(EditAnywhere, Category = "Frames") int32 Active = 1;
	UPROPERTY(EditAnywhere, Category = "Frames") int32 Recovery = 0;
	/** Преимущество на блоке / попадании / контрхите. Оглушения считаются из них. */
	UPROPERTY(EditAnywhere, Category = "Frames") int32 OnBlock = 0;
	UPROPERTY(EditAnywhere, Category = "Frames") int32 OnHit = 0;
	UPROPERTY(EditAnywhere, Category = "Frames") int32 OnCH = 0;

	/** stun / launch / knockdown */
	UPROPERTY(EditAnywhere, Category = "Effect") FString HitEffect;
	UPROPERTY(EditAnywhere, Category = "Effect") FString CHEffect;
	UPROPERTY(EditAnywhere, Category = "Effect") int32 Hitstop = 6;
	UPROPERTY(EditAnywhere, Category = "Effect") int32 Advance = 0;
	UPROPERTY(EditAnywhere, Category = "Effect") int32 PushBlock = 0;
	UPROPERTY(EditAnywhere, Category = "Effect") int32 PushHit = 0;
	UPROPERTY(EditAnywhere, Category = "Effect") int32 LaunchVel = 0;
	UPROPERTY(EditAnywhere, Category = "Effect") int32 Homing = 0;
	UPROPERTY(EditAnywhere, Category = "Effect") int32 LowStance = 0;
	/** Кнопка вырыва из броска: 1 или 2. */
	UPROPERTY(EditAnywhere, Category = "Effect") int32 BreakButton = 0;
	UPROPERTY(EditAnywhere, Category = "Effect") int32 CancelFrom = 0;
	UPROPERTY(EditAnywhere, Category = "Effect") int32 CancelTo = 0;

	UPROPERTY(EditAnywhere, Category = "Card") FString Notes;
};

/** Капсула-хитбокс в системе бойца, мм: X — вперёд, Y — вправо, Z — вверх. From = To = 0 — все активные кадры. */
USTRUCT()
struct FFightHitboxRow : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Hitbox") FString MoveId;
	UPROPERTY(EditAnywhere, Category = "Hitbox") int32 FromFrame = 0;
	UPROPERTY(EditAnywhere, Category = "Hitbox") int32 ToFrame = 0;
	UPROPERTY(EditAnywhere, Category = "Hitbox") int32 AX = 0;
	UPROPERTY(EditAnywhere, Category = "Hitbox") int32 AY = 0;
	UPROPERTY(EditAnywhere, Category = "Hitbox") int32 AZ = 0;
	UPROPERTY(EditAnywhere, Category = "Hitbox") int32 BX = 0;
	UPROPERTY(EditAnywhere, Category = "Hitbox") int32 BY = 0;
	UPROPERTY(EditAnywhere, Category = "Hitbox") int32 BZ = 0;
	UPROPERTY(EditAnywhere, Category = "Hitbox") int32 Radius = 0;
};
