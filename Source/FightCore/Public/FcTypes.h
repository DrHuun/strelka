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
	constexpr int32_t kNumButtons = 5;         // 1, 2, 3, 4 и «К»
	constexpr int32_t kLowParryWindow = 8;     // d/f за столько кадров до нижнего удара — парирование
	constexpr int32_t kParriedFrames = 34;     // сколько стоит тот, чей удар парировали
	constexpr int32_t kParryRecover = 14;      // сколько стоит парировавший (итого +20)

	// ---------- Кураж и злость (ТЗ, раздел 6) ----------
	constexpr int32_t kKurazhFrames = 600;     // 10 секунд
	constexpr int32_t kKurazhDamagePct = 10;
	constexpr int32_t kKurazhChipPct = 15;     // урон через блок, доля урона приёма
	constexpr int32_t kKurazhDashFrames = 10;  // «Рывок» за остаток Куража
	constexpr int32_t kKurazhDashSpeed = 120;
	constexpr int32_t kRageHealthPct = 25;     // «на злости» — здоровье ниже четверти
	constexpr int32_t kRageDamagePct = 10;

	// ---------- Движение (черновые числа прототипа) ----------
	constexpr int32_t kDashFrames = 16;
	constexpr int32_t kDashSpeed = 80;         // мм/кадр
	constexpr int32_t kBackdashFrames = 20;
	constexpr int32_t kBackdashSpeed = 55;
	constexpr int32_t kBackdashCrouchCancel = 6;
	constexpr int32_t kSidestepFrames = 14;
	constexpr int32_t kSidestepSpeed = 50;
	constexpr int32_t kSidestepAttackCancel = 6;
	constexpr int32_t kSidewalkSpeed = 30;     // сайдвок: удержание после сайдстепа
	constexpr int32_t kRunSpeed = 95;          // бег: удержание «вперёд» после рывка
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

	// ---------- Живой круг и разрушаемые арены (ТЗ, раздел 6) ----------
	constexpr int32_t kCrowdStunFrames = 30;     // оглушение после того, как толпа вытолкнула обратно
	constexpr int32_t kCrowdFavorBonus = 4;      // +4 кадра, если толпа за атакующего
	constexpr int32_t kCrowdBounceFrames = 10;   // отскок к центру
	constexpr int32_t kCrowdBounceSpeed = 45;
	constexpr int32_t kRespectMax = 100;         // шкала «Уважение толпы»
	constexpr int32_t kRespectCounterHit = 15;
	constexpr int32_t kRespectWall = 15;         // вмазка, толпа, пролом стены
	constexpr int32_t kRespectThrowBreak = 20;
	constexpr int32_t kRespectDovod = 30;
	constexpr int32_t kHeavyHitstop = 10;        // «тяжёлый» удар — с хитстопом от 10 кадров (таблица раздела 5)
	constexpr int32_t kArenaBreakFreeze = 90;    // вставка при разрушении: симуляция стоит 1,5 с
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
		In_DirMask = 15, In_BtnMask = In_1 | In_2 | In_3 | In_4 | In_K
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
		St_WallSplat,  // «Вмазка»: прибит к стене
		St_Run,        // бег
		St_Sidewalk,   // сайдвок
		St_CrowdBounce // «Живой круг»: толпа вытолкнула обратно, боец оглушён на ногах
	};

	enum ELevel : int32_t { Lv_High, Lv_Mid, Lv_Low, Lv_Throw };
	enum EEffect : int32_t { Fx_Stun, Fx_Launch, Fx_Knockdown };
	enum EHitResult : int32_t { Hr_None, Hr_Block, Hr_Hit, Hr_Counter, Hr_Throw, Hr_ThrowBreak, Hr_WallSplat, Hr_Parry, Hr_Armor, Hr_CrowdBounce, Hr_ArenaBreak };
	// Особая роль приёма.
	enum ESpecial : int32_t
	{
		Sp_None,
		Sp_KurazhStarter, // «заводила»: попадание включает Кураж
		Sp_Koronny,       // «Коронный»: сжигает остаток Куража
		Sp_Dovod,         // «Последний довод»: раз за раунд на злости
		Sp_NeedsKurazh    // продолжение, доступное только в Кураже
	};
	// Из какого положения выполняется приём: стоя, из полного приседа, при вставании, лёжа.
	enum EStance : int32_t { Sn_Stand, Sn_FullCrouch, Sn_WhileStanding, Sn_Grounded };
	// Ph_Intro — вступление раунда: бойцы стоят, ввод не принимается, таймер не идёт.
	enum EPhase : int32_t { Ph_Fight, Ph_RoundEnd, Ph_MatchOver, Ph_Intro };

	struct Vec3 { int32_t X, Y, Z; };
	struct Capsule { Vec3 A, B; int32_t R; };
}
