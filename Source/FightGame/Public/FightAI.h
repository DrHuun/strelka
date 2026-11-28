// ИИ-соперник для режима «игрок против ИИ» (ТЗ, раздел 8).
// ИИ — источник ввода, а не часть симуляции: он читает состояние и выдаёт такой же кадр ввода,
// как игрок с геймпадом. Поэтому случайность здесь допустима (свой генератор с зерном).
#pragma once

#include "CoreMinimal.h"
#include "FcSim.h"

class FIGHTGAME_API FFightAI
{
public:
	/** Level: 1 — лёгкий, 2 — средний, 3 — сложный. */
	void Reset(uint32 InSeed, int32 InLevel);

	/** Сырой кадр ввода (экранные направления) для игрока Me. Вызывать раз в кадр симуляции. */
	uint32 Think(const Fc::MatchState& S, int32 Me, const Fc::MoveSet& Mine, const Fc::MoveSet& Theirs);

private:
	uint32 Rand();
	bool Chance(int32 Percent) { return (int32)(Rand() % 100) < Percent; }
	void PlanMove(const Fc::MoveDef& M);

	uint32 Seed = 1;
	int32 Level = 2;

	TArray<uint32> Plan;      // заготовленный ввод в системе бойца (вперёд/назад), по кадрам
	int32 PlanCursor = 0;
	int32 Wait = 0;           // пауза до следующего решения
	int32 SeenAttackStart = -1;
	int32 Defence = 0;        // 0 — не защищается, 1 — блок стоя, 2 — блок сидя
	int32 SeenThrowFrame = -1;
};
