// FightCore — внутренние помощники (целочисленная математика, буфер ввода).
#pragma once

#include "FcSim.h"

namespace Fc
{
	// Целочисленный корень: детерминирован на любом железе.
	inline int64_t ISqrt(int64_t V)
	{
		if (V <= 0) return 0;
		uint64_t Op = (uint64_t)V, Res = 0, One = 1ull << 62;
		while (One > Op) One >>= 2;
		while (One != 0)
		{
			if (Op >= Res + One) { Op -= Res + One; Res = (Res >> 1) + One; }
			else Res >>= 1;
			One >>= 2;
		}
		return (int64_t)Res;
	}

	// Нормализация вектора на полу в Q12. false, если длина нулевая (выход не трогается).
	inline bool Normalize2(int32_t Dx, int32_t Dy, int32_t& OutX, int32_t& OutY)
	{
		const int64_t Len = ISqrt((int64_t)Dx * Dx + (int64_t)Dy * Dy);
		if (Len == 0) return false;
		OutX = (int32_t)((int64_t)Dx * kUnit / Len);
		OutY = (int32_t)((int64_t)Dy * kUnit / Len);
		return true;
	}

	inline int32_t BtnBit(int32_t B) { return (int32_t)In_1 << B; }

	// Обновление буфера ввода бойца. bFrozen — идёт хитстоп: возраст нажатий не растёт,
	// чтобы предввод «за 6–8 кадров до конца хитстопа» не сгорал.
	void UpdateInputBuffer(Fighter& F, uint32_t Rel, bool bFrozen);

	// Корневой приём под кнопки, направление и положение бойца; -1, если такого нет.
	int32_t FindMoveForInput(const MoveSet& Moves, int32_t Buttons, int32_t Dir, int32_t Stance);

	// Какой корневой приём просит буфер; -1, если никакой. Найденные нажатия расходуются.
	int32_t SelectBufferedMove(Fighter& F, const MoveSet& Moves, int32_t Stance);
}
