// FightCore — состояние матча. Одна плоская структура: только int32, без указателей и без выравнивающих дыр.
// Сохранить / восстановить = memcpy. Хэш считается прямо по байтам.
#pragma once

#include "FcTypes.h"

namespace Fc
{
	struct Fighter
	{
		// --- положение ---
		int32_t X, Y, Z;
		int32_t VelZ, Gravity;
		int32_t FaceX, FaceY;          // единичный вектор «вперёд», Q12
		int32_t PushVX, PushVY, PushFrames; // отталкивание после удара

		// --- состояние ---
		int32_t Health;
		int32_t State;                 // EState
		int32_t StateFrame;
		int32_t Stun;
		int32_t Crouching;             // хёртбокс низкий, верхние удары проходят над бойцом
		int32_t SideSign;              // направление сайдстепа / переката: +1 к камере, -1 от камеры

		// --- текущий приём ---
		int32_t MoveIdx;
		int32_t MoveFrame;             // 1 = первый кадр приёма
		int32_t MoveHasHit;

		// --- бросок ---
		int32_t ThrowMoveIdx;          // приём, которым бойца схватили (индекс в наборе соперника)
		int32_t ThrowFailed;           // нажата неверная кнопка вырыва

		// --- комбо (считается на том, кого бьют; сбрасывается, когда он снова может действовать) ---
		int32_t ComboHits;
		int32_t ComboDamage;
		int32_t SplatArmed;            // последний удар был с «Вмазкой»: коснётся стены — прилипнет; 2 — удар тяжёлый
		int32_t WallUsed;              // вмазка в этом комбо уже была
		int32_t SpinUsed;              // «Подкрут» в этом комбо уже был

		// --- Кураж и злость (раз за раунд) ---
		int32_t KurazhFrames;          // сколько кадров Куража осталось; 0 — не активен
		int32_t KurazhUsed;
		int32_t RageUsed;              // «Последний довод» уже потрачен
		int32_t KDash;                 // текущий рывок — «Рывок» за остаток Куража

		// --- буфер ввода ---
		int32_t PrevIn;                // ввод прошлого кадра в системе бойца
		int32_t PressAge[kNumButtons]; // кадров с нажатия кнопки 1..4 и «К»; 255 = израсходовано
		int32_t PressDir[kNumButtons]; // направление в момент нажатия
		int32_t FwdTapAge, BackTapAge; // для f,f и b,b
		int32_t DashBuf, DashBufAge;   // 1 = рывок, 2 = бэкдэш
		int32_t StepBuf, StepBufAge;   // +1 / -1
		int32_t DownHeld;              // сколько кадров держится чистое d
		int32_t RiseAge;               // кадров с момента вставания из приседа (для WS)
		int32_t ParryAge;              // кадров с момента, когда стик пришёл в d/f (парирование низа)

		// --- для тренировки и тестов (в логике боя не участвует) ---
		int32_t NoGuard;               // манекен не блокирует
		int32_t LastMoveIdx;
		int32_t LastMoveStart;         // кадр матча, на котором начался последний приём
		int32_t LastHitFrame;
		int32_t LastHitResult;         // EHitResult
		int32_t ActionableSince;       // кадр матча, с которого боец снова может действовать
	};

	struct MatchState
	{
		int32_t Frame;
		int32_t Hitstop;
		int32_t Freeze;                // вставка при разрушении арены: симуляция стоит, таймер тоже

		// --- арена ---
		int32_t Zone;                  // 0 — первая зона, 1 — вторая (после разрушения); держится до конца матча
		int32_t Respect[2];            // «Уважение толпы», 0..100; на максимуме толпа за игрока

		// --- матч и раунды ---
		int32_t Phase;                 // EPhase
		int32_t PhaseFrames;
		int32_t Timer;                 // кадров до конца раунда
		int32_t Round;                 // номер раунда с 1
		int32_t Wins[2];
		int32_t RoundWinner;           // 0 / 1, -1 — ничья (очко обоим)
		int32_t MatchWinner;

		// --- правила матча (задаются в InitMatch, дальше не меняются) ---
		int32_t RoundFrames;           // 0 — без таймера
		int32_t RoundsToWin;           // 0 — бесконечные раунды (тренировка)
		int32_t StartDistance;
		int32_t StartOffsetX;          // сдвиг стартовых позиций («сброс к стене»)
		int32_t IntroFrames;           // длина вступления раунда; 0 — без вступления

		// Счётчик событий попадания — отображение по нему запускает искры/звук и не дублирует их.
		int32_t EventCount;
		int32_t EventFrame;
		int32_t EventAttacker;
		int32_t EventResult;           // EHitResult
		int32_t EventDamage;
		int32_t EventX, EventY, EventZ;

		Fighter F[2];
	};

	static_assert(std::is_trivially_copyable<MatchState>::value, "MatchState must be memcpy-able");
	static_assert(std::has_unique_object_representations<MatchState>::value, "MatchState must have no padding");
	static_assert(sizeof(MatchState) % 4 == 0, "MatchState must be int32-packed");
}
