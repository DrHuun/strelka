// FightCore — откат (rollback), ТЗ раздел 14. Чистый C++, транспорт снаружи.
//
// Сессия — одна сторона сетевого матча. Каждый тик (1/60 с) она:
//   1. принимает пакеты соперника (Receive) — в любой момент между тиками;
//   2. Advance(свой ввод): если пришедший ввод соперника разошёлся с предсказанием,
//      восстанавливает состояние на нужный кадр и пересчитывает всё заново, затем считает новый кадр;
//   3. отдаёт пакет для отправки (BuildPacket).
//
// Свой ввод применяется с задержкой InputDelay кадров, ввод соперника до прихода предсказывается
// («делает то же, что в прошлом кадре»). Симуляция детерминирована, поэтому обе стороны приходят
// к одному состоянию; это проверяется хэшем каждые 60 кадров.
#pragma once

#include "FcSim.h"

namespace Fc
{
	constexpr int32_t kMaxRollback = 8;           // дальше не откатываемся: сторона ждёт соперника
	constexpr int32_t kMaxInputDelay = 3;
	constexpr int32_t kRbRing = 64;               // кольцо состояний и ввода (степень двойки)
	constexpr int32_t kRbInputsPerPacket = 16;    // сколько кадров ввода в пакете (запас на потери)
	constexpr int32_t kRbHashInterval = 60;
	constexpr int32_t kRbHashRing = 8;

	// Пакет — плоские данные, можно слать как есть.
	struct RbPacket
	{
		int32_t FirstFrame;                       // кадр первого ввода в пакете
		int32_t Count;
		int32_t AckFrame;                         // последний кадр ввода соперника, который у меня есть
		int32_t HashFrame;                        // контрольная точка: хэш состояния перед этим кадром
		uint64_t Hash;
		uint16_t Inputs[kRbInputsPerPacket];
	};

	struct RbStats
	{
		int32_t Rollbacks;        // сколько раз откатывались
		int32_t RollbackFrames;   // сколько кадров пересчитали всего
		int32_t MaxRollback;      // самый длинный откат
		int32_t LastRollback;     // откат в последнем тике (0 — не было)
		int32_t Stalls;           // тиков ожидания соперника
		int32_t Desyncs;          // несовпавших контрольных точек
		int32_t DesyncFrame;      // кадр первого рассинхрона, -1 — не было
	};

	class FIGHTCORE_API RollbackSession
	{
	public:
		// Правила матча — как в InitMatch. LocalPlayer — 0 или 1.
		void Init(const MatchData& Data, int32_t LocalPlayer, int32_t InputDelay,
			int32_t DistanceMm = kStartDistance, int32_t RoundSeconds = 0, int32_t RoundsToWin = 0);

		// Один тик. false — тик пропущен: соперник отстал больше чем на kMaxRollback кадров.
		// В этом случае ввод не записан — вызывающий должен подать его снова в следующий тик.
		bool Advance(uint32_t LocalRaw);

		void Receive(const RbPacket& Packet);
		void BuildPacket(RbPacket& Out) const;

		// Текущее состояние: то, что видит игрок (с предсказанным вводом соперника).
		const MatchState& Current() const { return State; }
		int32_t CurrentFrame() const { return Frame; }
		// Последний кадр, посчитанный на настоящем вводе обеих сторон.
		int32_t ConfirmedFrame() const { return (RemoteLast < Frame - 1) ? RemoteLast : Frame - 1; }
		const RbStats& Stats() const { return Stat; }

		// Последняя своя контрольная точка: кадр и хэш; false — ещё ни одной.
		bool LastCheckpoint(int32_t& OutFrame, uint64_t& OutHash) const;

	private:
		uint16_t PredictedRemote() const { return (RemoteLast >= 0) ? RemoteIn[RemoteLast & (kRbRing - 1)] : (uint16_t)0; }
		void SimulateFrame(int32_t F);
		void UpdateCheckpoints();
		void CheckRemoteHash(int32_t HashFrame, uint64_t Hash);

		MatchData Data;
		MatchState State;                 // состояние перед кадром Frame
		MatchState Snap[kRbRing];         // Snap[f] — состояние перед кадром f
		uint16_t LocalIn[kRbRing];
		uint16_t RemoteIn[kRbRing];       // настоящий ввод соперника (до RemoteLast)
		uint16_t UsedRemote[kRbRing];     // чем считали кадр: настоящим вводом или предсказанием

		int32_t Local;                    // номер локального игрока
		int32_t Delay;
		int32_t Frame;                    // сколько кадров посчитано
		int32_t RemoteLast;               // последний кадр с настоящим вводом соперника, -1 — нет
		int32_t PeerAck;                  // последний наш кадр, который соперник подтвердил
		int32_t FirstWrong;               // самый ранний кадр, посчитанный на неверном предсказании; -1 — нет

		int32_t NextHashFrame;
		int32_t HashFrames[kRbHashRing];
		uint64_t Hashes[kRbHashRing];
		int32_t NumHashes;
		int32_t PendingRemoteHashFrame;   // контрольная точка соперника, до которой мы ещё не дошли
		uint64_t PendingRemoteHash;

		RbStats Stat;
	};
}
