// FightCore — публичный интерфейс симуляции.
// Step получает по одному кадру ввода на игрока и неизменяемые данные матча; меняет только MatchState.
// Никакого DeltaTime, случайности и глобальных переменных.
#pragma once

#include "FcTypes.h"
#include "FcMoveData.h"
#include "FcState.h"

namespace Fc
{
	// RoundSeconds = 0 — без таймера; RoundsToWin = 0 — раунды идут бесконечно (тренировка).
	// По ТЗ бой: 60 секунд, до 2 побед. OffsetX сдвигает стартовые позиции вдоль оси X.
	// IntroFrames — вступление каждого раунда («Раунд первый — понеслась!»): столько кадров бойцы стоят.
	FIGHTCORE_API void InitMatch(MatchState& S, int32_t DistanceMm = kStartDistance, int32_t RoundSeconds = 0,
		int32_t RoundsToWin = 0, int32_t OffsetX = 0, int32_t IntroFrames = 0);

	// Один кадр симуляции (1/60 с). Raw0 / Raw1 — сырые маски EInput с экранными направлениями.
	FIGHTCORE_API void Step(MatchState& S, const MatchData& Data, uint32_t Raw0, uint32_t Raw1);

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
