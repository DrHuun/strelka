// FightCore — данные приёмов. Приёмы приходят снаружи (CSV), код симуляции их только читает.
#pragma once

#include "FcTypes.h"

namespace Fc
{
	constexpr int32_t kMaxMoves = 64;
	constexpr int32_t kMaxHitboxes = 4;

	// Хитбокс-капсула в системе бойца: X — вперёд, Y — вправо, Z — вверх, мм.
	// Кадры — номера кадров приёма (1 = первый). From = To = 0 означает «все активные кадры».
	struct HitboxDef
	{
		int32_t FromFrame, ToFrame;
		Vec3 A, B;
		int32_t Radius;
	};

	struct MoveDef
	{
		char Id[16];

		int32_t Buttons;     // маска In_1..In_4
		int32_t Dir;         // EDir: направление в момент нажатия (Dir_N — без требования)
		int32_t Parent;      // индекс приёма, из которого это продолжение связки; -1 — корневой
		int32_t Level;       // ELevel
		int32_t Damage;

		int32_t Startup;     // кадр первого попадания (i10 = 10)
		int32_t Active;
		int32_t Recovery;

		int32_t BlockStun;   // оглушения, уже пересчитанные из преимущества
		int32_t HitStun;
		int32_t CHStun;
		int32_t HitEffect;   // EEffect
		int32_t CHEffect;

		int32_t Hitstop;     // 6 лёгкий / 10 тяжёлый
		int32_t Advance;     // подшаг вперёд за стартап, мм
		int32_t PushBlock;   // отталкивание соперника, мм
		int32_t PushHit;
		int32_t LaunchVel;   // мм/кадр вверх
		int32_t Homing;      // самонаведение: доворачивается весь стартап
		int32_t LowStance;   // боец во время приёма сидит (верхние проходят над ним)
		int32_t BreakButton; // In_1 или In_2 — чем вырывается бросок
		int32_t CancelFrom;  // окно отмены в продолжение связки, кадры приёма
		int32_t CancelTo;

		int32_t NumHitboxes;
		HitboxDef Hitboxes[kMaxHitboxes];
	};

	struct MoveSet
	{
		int32_t Num;
		MoveDef Moves[kMaxMoves];
	};

	inline int32_t MoveTotalFrames(const MoveDef& M) { return M.Startup + M.Active - 1 + M.Recovery; }

	// Преимущество N при попадании первым активным кадром <=> оглушение = N + (Active - 1) + Recovery.
	inline int32_t StunFromAdvantage(const MoveDef& M, int32_t Advantage) { return Advantage + M.Active - 1 + M.Recovery; }
	inline int32_t AdvantageFromStun(const MoveDef& M, int32_t Stun) { return Stun - (M.Active - 1) - M.Recovery; }
}
