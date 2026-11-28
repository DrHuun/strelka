// FightCore — публичный интерфейс симуляции.
// Step получает по одному кадру ввода на игрока и данные приёмов; меняет только MatchState.
// Никакого DeltaTime, случайности и глобальных переменных.
#pragma once

#include "FcTypes.h"
#include "FcMoveData.h"
#include "FcState.h"

namespace Fc
{
	FIGHTCORE_API void InitMatch(MatchState& S, int32_t DistanceMm = kStartDistance);

	// Один кадр симуляции (1/60 с). Raw0 / Raw1 — сырые маски EInput с экранными направлениями.
	FIGHTCORE_API void Step(MatchState& S, const MoveSet& Moves, uint32_t Raw0, uint32_t Raw1);

	FIGHTCORE_API uint64_t HashState(const MatchState& S);

	inline void SaveState(const MatchState& S, MatchState& Out) { std::memcpy(&Out, &S, sizeof(MatchState)); }
	inline void LoadState(MatchState& S, const MatchState& In) { std::memcpy(&S, &In, sizeof(MatchState)); }

	// --- чтение для отображения и тестов ---
	FIGHTCORE_API bool IsActionable(const Fighter& F);
	FIGHTCORE_API Capsule GetHurtbox(const Fighter& F);
	// Хитбокс приёма в мировых координатах; false, если на кадре Frame он не активен.
	FIGHTCORE_API bool GetHitbox(const Fighter& F, const MoveDef& M, int32_t HitboxIdx, int32_t Frame, Capsule& Out);
	FIGHTCORE_API bool CapsulesOverlap(const Capsule& A, const Capsule& B);
	// Ось камеры: единичный вектор (Q12) от игрока 1 к игроку 2. Камера стоит справа от неё.
	FIGHTCORE_API void GetAxis(const MatchState& S, int32_t& AxOut, int32_t& AyOut);

	// --- ввод ---
	FIGHTCORE_API uint32_t CleanSocd(uint32_t Raw);                // влево+вправо и вверх+вниз = нейтраль
	FIGHTCORE_API uint32_t ToRelative(uint32_t Raw, int32_t Player); // экранные направления -> назад/вперёд
	FIGHTCORE_API int32_t DirOf(uint32_t Rel);
}
