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
	/** Нотация Tekken: 1 / d/f+2 / 1+3 / "1,2" (для продолжения берётся часть после последней запятой).
	 *  Положение: WS+4 — при вставании, FC+1 — из полного приседа, GND+4 — лёжа. K — кнопка Куража. */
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
	/** Кнопка вырыва из броска: 1, 2 или 12 (обе сразу). */
	UPROPERTY(EditAnywhere, Category = "Effect") int32 BreakButton = 0;
	UPROPERTY(EditAnywhere, Category = "Effect") int32 CancelFrom = 0;
	UPROPERTY(EditAnywhere, Category = "Effect") int32 CancelTo = 0;
	/** У стены прибивает соперника («Вмазка»). */
	UPROPERTY(EditAnywhere, Category = "Effect") int32 WallSplat = 0;
	/** В воздушном комбо закручивает соперника («Подкрут»). */
	UPROPERTY(EditAnywhere, Category = "Effect") int32 Spin = 0;
	/** Достаёт лежачего. */
	UPROPERTY(EditAnywhere, Category = "Effect") int32 HitsGround = 0;
	/** Особая роль: starter (заводила Куража) / koronny («Коронный») / dovod («Последний довод») / kurazh (только в Кураже). */
	UPROPERTY(EditAnywhere, Category = "Effect") FString Special;
	/** «Напролом»: броня от верхних и средних ударов в стартапе и на активных кадрах. */
	UPROPERTY(EditAnywhere, Category = "Effect") int32 Armor = 0;
	/** Бросок ловит и сидящего. */
	UPROPERTY(EditAnywhere, Category = "Effect") int32 GrabsCrouch = 0;

	/** Клип приёма — имя анимации из Content/Fighters (Punch_Jab, Kick_Mid...). Пусто — клип подбирается по кнопке. */
	UPROPERTY(EditAnywhere, Category = "Visual") FString Clip;
	/** На каком проценте клипа удар достаёт: этот момент совмещается с первым активным кадром. 0 — клип растянут на весь приём. */
	UPROPERTY(EditAnywhere, Category = "Visual") int32 ClipHit = 0;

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

/** Строка Content/Data/Fighters.csv: боец и его общие параметры. */
USTRUCT()
struct FFightFighterRow : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Fighter") FString Name;
	/** Имя файлов: Moves_<File>.csv и Hitboxes_<File>.csv */
	UPROPERTY(EditAnywhere, Category = "Fighter") FString File;
	/** Коэффициент получаемого урона в процентах (раздел 5: Гена 90, Марина 105). */
	UPROPERTY(EditAnywhere, Category = "Fighter") int32 DamageTakenPct = 100;
	UPROPERTY(EditAnywhere, Category = "Fighter") int32 WalkFwd = 30;
	UPROPERTY(EditAnywhere, Category = "Fighter") int32 WalkBack = 24;
	UPROPERTY(EditAnywhere, Category = "Fighter") FString Style;
	UPROPERTY(EditAnywhere, Category = "Fighter") FString Archetype;
	/** 1 - for beginners, 3 - for experts (section 4). */
	UPROPERTY(EditAnywhere, Category = "Fighter") int32 Difficulty = 1;
	/** Body model in Content/Fighters: Male / Female. */
	UPROPERTY(EditAnywhere, Category = "Fighter") FString Model;
	UPROPERTY(EditAnywhere, Category = "Fighter") FString Notes;
};
