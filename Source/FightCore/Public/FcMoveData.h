// FightCore — неизменяемые данные матча: приёмы бойцов и схема арены.
// Приходят снаружи (CSV), код симуляции их только читает. В состояние матча не входят.
#pragma once

#include "FcTypes.h"

namespace Fc
{
	constexpr int32_t kMaxMoves = 64;
	constexpr int32_t kMaxHitboxes = 4;
	constexpr int32_t kMaxWalls = 16;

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
		int32_t Stance;      // EStance: стоя / FC / WS / лёжа
		int32_t Parent;      // индекс приёма, из которого это продолжение (связка или цепной бросок); -1 — корневой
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
		int32_t BreakButton; // In_1, In_2 или In_1|In_2 — чем вырывается бросок
		int32_t CancelFrom;  // окно отмены в продолжение связки, кадры приёма
		int32_t CancelTo;
		int32_t WallSplat;   // у стены прибивает соперника («Вмазка»)
		int32_t Spin;        // в воздушном комбо закручивает соперника («Подкрут»), раз за комбо
		int32_t HitsGround;  // достаёт лежачего
		int32_t Special;     // ESpecial
		int32_t Armor;       // «Напролом»: в стартапе и на активных кадрах верхние и средние удары не прерывают
		int32_t GrabsCrouch; // бросок ловит и сидящего

		int32_t NumHitboxes;
		HitboxDef Hitboxes[kMaxHitboxes];
	};

	// Набор приёмов и параметры одного бойца.
	struct MoveSet
	{
		int32_t Num;
		int32_t DamageTakenPct; // коэффициент получаемого урона, 100 = обычный
		int32_t WalkFwd;        // мм/кадр
		int32_t WalkBack;
		MoveDef Moves[kMaxMoves];
	};

	// Стена — отрезок A->B на полу; арена — слева от него (обход против часовой стрелки).
	// Breakable — разрушаемый элемент: тяжёлый удар (или любой с «Вмазкой» в Кураже) проламывает его,
	// и бой переходит во вторую зону арены.
	struct WallDef { int32_t Ax, Ay, Bx, By; int32_t Breakable; };

	// Упрощённая схема арены для симуляции (ТЗ, раздел 9): отрезки стен и/или круглая граница без стены.
	struct ArenaDef
	{
		int32_t Radius;      // > 0 — открытая арена: бойцов просто не выпускает за круг
		int32_t CrowdRadius; // > 0 — «Живой круг»: граница — кольцо зрителей, оно выталкивает обратно
		int32_t NumWalls;
		WallDef Walls[kMaxWalls];
	};

	struct MatchData
	{
		const MoveSet* Moves[2];
		const ArenaDef* Arena;
		const ArenaDef* Zone2;   // вторая зона арены после разрушения; nullptr — её нет
	};

	inline int32_t MoveTotalFrames(const MoveDef& M) { return M.Startup + M.Active - 1 + M.Recovery; }

	// Преимущество N при попадании первым активным кадром <=> оглушение = N + (Active - 1) + Recovery.
	inline int32_t StunFromAdvantage(const MoveDef& M, int32_t Advantage) { return Advantage + M.Active - 1 + M.Recovery; }
	inline int32_t AdvantageFromStun(const MoveDef& M, int32_t Stun) { return Stun - (M.Active - 1) - M.Recovery; }

	inline void MakeOpenArena(ArenaDef& A, int32_t RadiusMm)
	{
		std::memset(&A, 0, sizeof(ArenaDef));
		A.Radius = RadiusMm;
	}

	// Квадратная закрытая арена со стороной 2 * HalfMm.
	inline void MakeBoxArena(ArenaDef& A, int32_t HalfMm)
	{
		std::memset(&A, 0, sizeof(ArenaDef));
		A.NumWalls = 4;
		A.Walls[0] = WallDef{ -HalfMm, -HalfMm,  HalfMm, -HalfMm, 0 };
		A.Walls[1] = WallDef{  HalfMm, -HalfMm,  HalfMm,  HalfMm, 0 }; // правая стена (+X)
		A.Walls[2] = WallDef{  HalfMm,  HalfMm, -HalfMm,  HalfMm, 0 };
		A.Walls[3] = WallDef{ -HalfMm,  HalfMm, -HalfMm, -HalfMm, 0 };
	}

	// «Живой круг»: стен нет, граница — толпа.
	inline void MakeCrowdArena(ArenaDef& A, int32_t RadiusMm)
	{
		std::memset(&A, 0, sizeof(ArenaDef));
		A.CrowdRadius = RadiusMm;
	}
}
