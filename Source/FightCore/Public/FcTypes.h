// FightCore — базовые типы. Чистый C++: без Unreal, без float, без указателей в состоянии.
#pragma once

#include <cstdint>
#include <cstring>
#include <type_traits>

// Вне Unreal модуль собирается статически, и FIGHTCORE_API пуст.
// Под UBT макрос приходит снаружи как DLLEXPORT / DLLIMPORT; заголовки движка мы не подключаем,
// поэтому сами раскрываем эти два слова (тем же текстом, что и движок).
#ifndef FIGHTCORE_API
#define FIGHTCORE_API
#elif !defined(DLLEXPORT)
#if defined(_MSC_VER)
#define DLLEXPORT __declspec(dllexport)
#define DLLIMPORT __declspec(dllimport)
#else
#define DLLEXPORT __attribute__((visibility("default")))
#define DLLIMPORT __attribute__((visibility("default")))
#endif
#endif

namespace Fc
{
	// ---------- Единицы ----------
	// Длины — целые миллиметры. Единичные векторы — Q12 (4096 = 1.0). Время — кадры (60 Гц).
	// Оси: X, Y — пол, Z — вверх. «Право» бойца = поворот его «вперёд» на +90° вокруг Z: (-fy, fx).
	constexpr int32_t kTickRate = 60;
	constexpr int32_t kUnit = 4096;

	// ---------- Правила (ТЗ, разделы 5 и 7) ----------
	constexpr int32_t kMaxHealth = 180;
	constexpr int32_t kInputBuffer = 8;        // предввод: 6–8 кадров
	constexpr int32_t kDoubleTapWindow = 12;   // f,f / b,b: 10–12 кадров
	constexpr int32_t kSimulWindow = 2;        // 1+2: расхождение до 2 кадров
	constexpr int32_t kSidestepTapMax = 6;     // d отпущено за <=6 кадров — сайдстеп, иначе присед
	constexpr int32_t kThrowBreakWindow = 20;  // окно вырыва
	constexpr int32_t kCounterHitBonusPct = 20;
	constexpr int32_t kCounterHitStopBonus = 4;
	constexpr int32_t kWsWindow = 10;          // сколько кадров после вставания ещё считается WS
	constexpr int32_t kRoundEndFrames = 120;   // пауза между раундами

	// ---------- Движение (черновые числа прототипа) ----------
	constexpr int32_t kDashFrames = 16;
	constexpr int32_t kDashSpeed = 80;         // мм/кадр
	constexpr int32_t kBackdashFrames = 20;
	constexpr int32_t kBackdashSpeed = 55;
	constexpr int32_t kBackdashCrouchCancel = 6;
	constexpr int32_t kSidestepFrames = 14;
	constexpr int32_t kSidestepSpeed = 50;
	constexpr int32_t kSidestepAttackCancel = 6;
	constexpr int32_t kPushRadius = 300;
	constexpr int32_t kStartDistance = 2000;

	// ---------- Подброс, джаггл, пол, стена ----------
	constexpr int32_t kGravity = 5;            // мм/кадр^2
	constexpr int32_t kJugglePop = 60;         // подскок от удара в воздухе
	constexpr int32_t kJugglePopDecay = 8;     // минус за каждый удар комбо
	constexpr int32_t kJugglePopMin = 20;
	constexpr int32_t kJuggleGravityGrowth = 1;
	constexpr int32_t kSpinFrames = 50;       // «Подкрут»: сколько соперник крутится на ногах
	constexpr int32_t kWallSplatFrames = 36;   // «Вмазка»: сколько висит на стене
	constexpr int32_t kWallSplatHitstop = 12;
	constexpr int32_t kDownMinFrames = 20;     // раньше с пола не встать
	constexpr int32_t kDownMaxFrames = 60;     // дольше лежать нельзя
	constexpr int32_t kGetUpFrames = 20;
	constexpr int32_t kTechGetUpFrames = 10;   // технический подъём — вдвое быстрее
	constexpr int32_t kTechWindow = 8;         // кнопка за столько кадров до приземления
	constexpr int32_t kRollFrames = 24;
	constexpr int32_t kRollSpeed = 40;
	constexpr int32_t kGroundDamagePct = 50;   // добивание лежачего
	constexpr int32_t kThrowRecover = 30;
	constexpr int32_t kThrowBreakRecover = 20;
	constexpr int32_t kPushFrames = 8;

	// ---------- Ввод ----------
	// Сырой кадр ввода — экранные направления. Симуляция сама переводит их в «относительно бойца».
	enum EInput : uint32_t
	{
		In_Up = 1, In_Down = 2, In_Left = 4, In_Right = 8,
		In_1 = 16, In_2 = 32, In_3 = 64, In_4 = 128, In_K = 256,
		// после перевода в систему бойца:
		In_Back = In_Left, In_Fwd = In_Right,
		In_DirMask = 15, In_BtnMask = In_1 | In_2 | In_3 | In_4
	};

	enum EDir : int32_t { Dir_N, Dir_F, Dir_DF, Dir_D, Dir_DB, Dir_B, Dir_UB, Dir_U, Dir_UF };

	enum EState : int32_t
	{
		St_Idle,       // стоит / идёт
		St_Crouch,
		St_Dash,
		St_Backdash,
		St_Sidestep,
		St_Attack,
		St_HitStun,
		St_BlockStun,
		St_Air,        // подброшен
		St_Down,       // лежит: бьётся только приёмами с меткой HitsGround
		St_ThrowHold,  // держит захват, идёт окно вырыва
		St_Thrown,     // в захвате
		St_Recover,    // общий таймер восстановления (после броска / вырыва)
		St_KO,
		St_GetUp,      // встаёт (неуязвим)
		St_Roll,       // перекат в сторону с пола (неуязвим)
		St_Spin,       // «Подкрут»: закручен, комбо продолжается
		St_WallSplat   // «Вмазка»: прибит к стене
	};

	enum ELevel : int32_t { Lv_High, Lv_Mid, Lv_Low, Lv_Throw };
	enum EEffect : int32_t { Fx_Stun, Fx_Launch, Fx_Knockdown };
	enum EHitResult : int32_t { Hr_None, Hr_Block, Hr_Hit, Hr_Counter, Hr_Throw, Hr_ThrowBreak, Hr_WallSplat };
	// Из какого положения выполняется приём: стоя, из полного приседа, при вставании, лёжа.
	enum EStance : int32_t { Sn_Stand, Sn_FullCrouch, Sn_WhileStanding, Sn_Grounded };
	enum EPhase : int32_t { Ph_Fight, Ph_RoundEnd, Ph_MatchOver };

	struct Vec3 { int32_t X, Y, Z; };
	struct Capsule { Vec3 A, B; int32_t R; };
}
