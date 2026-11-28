// FightCore — откат (rollback). См. FcRollback.h.
#include "FcRollback.h"

namespace Fc
{
	static constexpr int32_t kMask = kRbRing - 1;

	void RollbackSession::Init(const MatchData& InData, int32_t LocalPlayer, int32_t InputDelay,
		int32_t DistanceMm, int32_t RoundSeconds, int32_t RoundsToWin)
	{
		Data = InData;
		Local = LocalPlayer;
		Delay = InputDelay < 0 ? 0 : (InputDelay > kMaxInputDelay ? kMaxInputDelay : InputDelay);
		Frame = 0;
		RemoteLast = -1;
		PeerAck = -1;
		FirstWrong = -1;
		NextHashFrame = kRbHashInterval;
		NumHashes = 0;
		PendingRemoteHashFrame = -1;
		PendingRemoteHash = 0;
		std::memset(LocalIn, 0, sizeof(LocalIn));
		std::memset(RemoteIn, 0, sizeof(RemoteIn));
		std::memset(UsedRemote, 0, sizeof(UsedRemote));
		std::memset(HashFrames, 0, sizeof(HashFrames));
		std::memset(Hashes, 0, sizeof(Hashes));
		std::memset(&Stat, 0, sizeof(Stat));
		Stat.DesyncFrame = -1;
		InitMatch(State, DistanceMm, RoundSeconds, RoundsToWin);
	}

	void RollbackSession::SimulateFrame(int32_t F)
	{
		// Свой ввод для кадра F известен всегда (он введён на Delay кадров раньше).
		// Ввод соперника — настоящий, если уже пришёл, иначе предсказание.
		const uint16_t Mine = LocalIn[F & kMask];
		const uint16_t Theirs = (F <= RemoteLast) ? RemoteIn[F & kMask] : PredictedRemote();
		UsedRemote[F & kMask] = Theirs;

		SaveState(State, Snap[F & kMask]);
		if (Local == 0) Step(State, Data, Mine, Theirs);
		else Step(State, Data, Theirs, Mine);
	}

	bool RollbackSession::Advance(uint32_t LocalRaw)
	{
		Stat.LastRollback = 0;

		// 1. Откат: пришёл ввод, который не совпал с предсказанием.
		if (FirstWrong >= 0)
		{
			const int32_t From = FirstWrong;
			const int32_t To = Frame;
			FirstWrong = -1;
			LoadState(State, Snap[From & kMask]);
			for (int32_t F = From; F < To; ++F) SimulateFrame(F);

			const int32_t Count = To - From;
			Stat.Rollbacks++;
			Stat.RollbackFrames += Count;
			Stat.LastRollback = Count;
			if (Count > Stat.MaxRollback) Stat.MaxRollback = Count;
		}

		UpdateCheckpoints();

		// 2. Соперник отстал слишком сильно — ждём его, чтобы откат не вышел за предел.
		if (Frame - (RemoteLast + 1) >= kMaxRollback)
		{
			Stat.Stalls++;
			return false;
		}

		// 3. Свой ввод уходит в будущее на Delay кадров; первые Delay кадров матча — пустые.
		LocalIn[(Frame + Delay) & kMask] = (uint16_t)LocalRaw;

		// 4. Новый кадр.
		SimulateFrame(Frame);
		Frame++;
		UpdateCheckpoints();
		return true;
	}

	void RollbackSession::Receive(const RbPacket& Packet)
	{
		if (Packet.AckFrame > PeerAck) PeerAck = Packet.AckFrame;

		for (int32_t I = 0; I < Packet.Count && I < kRbInputsPerPacket; ++I)
		{
			const int32_t F = Packet.FirstFrame + I;
			if (F != RemoteLast + 1) continue; // уже есть или дыра (дыру закроет следующий пакет)
			const uint16_t In = Packet.Inputs[I];
			RemoteIn[F & kMask] = In;
			RemoteLast = F;
			// Кадр уже посчитан на предсказании и оно не сбылось — запоминаем, откуда пересчитывать.
			if (F < Frame && UsedRemote[F & kMask] != In && (FirstWrong < 0 || F < FirstWrong)) FirstWrong = F;
		}

		if (Packet.HashFrame > 0) CheckRemoteHash(Packet.HashFrame, Packet.Hash);
	}

	void RollbackSession::BuildPacket(RbPacket& Out) const
	{
		std::memset(&Out, 0, sizeof(RbPacket));
		// Шлём всё, что соперник ещё не подтвердил (не больше 16 кадров), — потерянный пакет закроет следующий.
		const int32_t LastLocal = Frame + Delay - 1; // последний кадр, для которого наш ввод уже записан
		int32_t First = PeerAck + 1;
		if (First < 0) First = 0;
		int32_t Count = LastLocal - First + 1;
		if (Count > kRbInputsPerPacket) Count = kRbInputsPerPacket;
		if (Count < 0) Count = 0;
		Out.FirstFrame = First;
		Out.Count = Count;
		for (int32_t I = 0; I < Count; ++I) Out.Inputs[I] = LocalIn[(First + I) & kMask];
		Out.AckFrame = RemoteLast;

		if (NumHashes > 0)
		{
			const int32_t Slot = (NumHashes - 1) % kRbHashRing;
			Out.HashFrame = HashFrames[Slot];
			Out.Hash = Hashes[Slot];
		}
	}

	bool RollbackSession::LastCheckpoint(int32_t& OutFrame, uint64_t& OutHash) const
	{
		if (NumHashes == 0) return false;
		const int32_t Slot = (NumHashes - 1) % kRbHashRing;
		OutFrame = HashFrames[Slot];
		OutHash = Hashes[Slot];
		return true;
	}

	// Контрольная точка — хэш состояния ПЕРЕД кадром NextHashFrame, когда все кадры до него
	// посчитаны на настоящем вводе обеих сторон и ожидающих откатов нет.
	void RollbackSession::UpdateCheckpoints()
	{
		while (FirstWrong < 0 && NextHashFrame <= Frame && NextHashFrame - 1 <= RemoteLast)
		{
			const MatchState& At = (NextHashFrame == Frame) ? State : Snap[NextHashFrame & kMask];
			const int32_t Slot = NumHashes % kRbHashRing;
			HashFrames[Slot] = NextHashFrame;
			Hashes[Slot] = HashState(At);
			NumHashes++;
			NextHashFrame += kRbHashInterval;

			if (PendingRemoteHashFrame == HashFrames[Slot])
			{
				const uint64_t Theirs = PendingRemoteHash;
				PendingRemoteHashFrame = -1;
				CheckRemoteHash(HashFrames[Slot], Theirs);
			}
		}
	}

	void RollbackSession::CheckRemoteHash(int32_t HashFrame, uint64_t Hash)
	{
		const int32_t Have = NumHashes < kRbHashRing ? NumHashes : kRbHashRing;
		for (int32_t I = 0; I < Have; ++I)
		{
			if (HashFrames[I] != HashFrame) continue;
			if (Hashes[I] != Hash)
			{
				Stat.Desyncs++;
				if (Stat.DesyncFrame < 0) Stat.DesyncFrame = HashFrame;
			}
			return;
		}
		// До этой точки мы ещё не дошли — сверим, когда дойдём.
		if (HashFrame >= NextHashFrame)
		{
			PendingRemoteHashFrame = HashFrame;
			PendingRemoteHash = Hash;
		}
	}
}
