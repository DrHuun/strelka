// Автотест 3: откат (rollback), ТЗ раздел 14 и критерий раздела 19:
// «При пинге 100 мс и потерях 1% средний откат — не больше 4 кадров, рассинхронов нет».
//
// Два «клиента» в одном процессе: у каждого своя сессия отката и своя запись ввода, между ними —
// имитатор сети с задержкой, джиттером и потерями. Контрольные точки (хэш каждые 60 кадров)
// сверяются между клиентами и с эталоном — обычным прогоном без сети на том же вводе.
#include "Misc/AutomationTest.h"
#include "HAL/PlatformTime.h"
#include "FightNetSim.h"
#include "FightTestUtil.h"
#include "FcRollback.h"

using namespace FightTest;

namespace
{
	struct FNetProfile
	{
		const TCHAR* Name;
		int32 DelayFrames;   // в одну сторону
		int32 JitterFrames;
		int32 LossPermille;
		int32 InputDelay;
	};

	struct FNetResult
	{
		int32 Checkpoints = 0;
		int32 Mismatches = 0;       // расхождения между клиентами или с эталоном
		int32 Desyncs = 0;          // что заметили сами сессии
		int32 Rollbacks = 0;
		int32 RollbackFrames = 0;
		int32 MaxRollback = 0;
		int32 Stalls = 0;
		int32 Frames = 0;
		int32 Lost = 0;
		int32 Sent = 0;
	};

	void RunNetMatch(const Fc::MatchData& Data, const FInputTape& Tape, const FNetProfile& Net, uint32 Seed, FNetResult& Out)
	{
		// Сессии большие (кольцо состояний) — держим их в куче, не на стеке.
		TUniquePtr<Fc::RollbackSession> Peer[2] = { MakeUnique<Fc::RollbackSession>(), MakeUnique<Fc::RollbackSession>() };
		Peer[0]->Init(Data, 0, Net.InputDelay, Fc::kStartDistance, 60, 0);
		Peer[1]->Init(Data, 1, Net.InputDelay, Fc::kStartDistance, 60, 0);

		FFightNetSim Wire[2]; // Wire[i] — от клиента i к другому
		for (int32 I = 0; I < 2; ++I)
		{
			Wire[I].Reset(Seed + (uint32)I * 977u);
			Wire[I].DelayFrames = Net.DelayFrames;
			Wire[I].JitterFrames = Net.JitterFrames;
			Wire[I].LossPermille = Net.LossPermille;
		}

		TMap<int32, uint64> Checkpoints[2];
		int32 Cursor[2] = { 0, 0 };
		const int32 NumTicks = Tape.P[0].Num();

		for (int32 Tick = 0; Tick < NumTicks; ++Tick)
		{
			for (int32 I = 0; I < 2; ++I)
			{
				Wire[1 - I].Deliver(Tick, [&](const Fc::RbPacket& Packet) { Peer[I]->Receive(Packet); });
			}
			for (int32 I = 0; I < 2; ++I)
			{
				// Если сессия ждёт соперника, тот же ввод подаётся снова в следующий тик.
				if (Cursor[I] < NumTicks && Peer[I]->Advance(Tape.P[I][Cursor[I]])) ++Cursor[I];

				Fc::RbPacket Packet;
				Peer[I]->BuildPacket(Packet);
				Wire[I].Send(Tick, Packet);

				int32 Frame;
				uint64 Hash;
				if (Peer[I]->LastCheckpoint(Frame, Hash)) Checkpoints[I].Add(Frame, Hash);
			}
		}

		// Эталон: тот же ввод без сети. Ввод каждого игрока сдвинут на задержку ввода.
		Fc::MatchState Ref;
		Fc::InitMatch(Ref, Fc::kStartDistance, 60, 0);
		const int32 LastFrame = FMath::Min(Peer[0]->ConfirmedFrame(), Peer[1]->ConfirmedFrame());
		for (int32 F = 0; F <= LastFrame; ++F)
		{
			if (F > 0 && F % Fc::kRbHashInterval == 0)
			{
				const uint64 Expected = Fc::HashState(Ref);
				const uint64* A = Checkpoints[0].Find(F);
				const uint64* B = Checkpoints[1].Find(F);
				if (A && B)
				{
					++Out.Checkpoints;
					if (*A != *B || *A != Expected) ++Out.Mismatches;
				}
			}
			const int32 Src = F - Net.InputDelay;
			const uint32 In0 = (Src >= 0) ? Tape.P[0][Src] : 0;
			const uint32 In1 = (Src >= 0) ? Tape.P[1][Src] : 0;
			Fc::Step(Ref, Data, In0, In1);
		}

		for (int32 I = 0; I < 2; ++I)
		{
			const Fc::RbStats& St = Peer[I]->Stats();
			Out.Desyncs += St.Desyncs;
			Out.Rollbacks += St.Rollbacks;
			Out.RollbackFrames += St.RollbackFrames;
			Out.MaxRollback = FMath::Max(Out.MaxRollback, St.MaxRollback);
			Out.Stalls += St.Stalls;
			Out.Frames += Peer[I]->CurrentFrame();
			Out.Lost += Wire[I].Lost;
			Out.Sent += Wire[I].Sent;
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrelkaRollbackTest, "Strelka.FightCore.Rollback",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FStrelkaRollbackTest::RunTest(const FString& Parameters)
{
	FWorld World;
	TArray<FString> Errors;
	if (!World.Load(Errors))
	{
		AddError(TEXT("Не загрузился ростер"));
		return false;
	}
	for (const FString& E : Errors) AddError(E);
	const int32 NumFighters = World.Roster.Fighters.Num();

	// 3 кадра в одну сторону = 50 мс, то есть пинг 100 мс.
	static const FNetProfile Profiles[] = {
		{ TEXT("идеальная сеть"),                  0, 0,  0, 0 },
		{ TEXT("пинг 100 мс, потери 1%"),          3, 1, 10, 2 },
		{ TEXT("пинг 200 мс, потери 5%, джиттер"), 6, 3, 50, 3 },
	};

	const int32 NumTapes = 24;
	const int32 TicksPerTape = 60 * 60;

	for (const FNetProfile& Net : Profiles)
	{
		FNetResult Total;
		for (int32 M = 0; M < NumTapes; ++M)
		{
			const Fc::MatchData Data = World.Data(M % NumFighters, (M / NumFighters) % NumFighters, true);
			const FInputTape Tape = MakeTape(0xBADC0DE0u + (uint32)M * 104729u, TicksPerTape);
			RunNetMatch(Data, Tape, Net, 0x1234567u + (uint32)M * 31u, Total);
		}

		const double AvgRollback = Total.Rollbacks > 0 ? (double)Total.RollbackFrames / Total.Rollbacks : 0.0;
		const FString Who = FString(Net.Name) + TEXT(": ");
		TestTrue(Who + TEXT("контрольные точки сверялись"), Total.Checkpoints > NumTapes * 20);
		TestEqual(Who + TEXT("расхождений с эталоном и между клиентами"), Total.Mismatches, 0);
		TestEqual(Who + TEXT("рассинхронов, замеченных сессиями"), Total.Desyncs, 0);
		TestTrue(Who + TEXT("откат не длиннее 8 кадров"), Total.MaxRollback <= Fc::kMaxRollback);
		if (Net.LossPermille <= 10)
		{
			// критерий раздела 19
			TestTrue(Who + TEXT("средний откат не больше 4 кадров"), AvgRollback <= 4.0);
		}
		// Даже без задержки ввод соперника за текущий тик приходит только к следующему — отсюда откат на один кадр.
		if (Net.DelayFrames == 0) TestTrue(Who + TEXT("без задержки откат не длиннее одного кадра"), Total.MaxRollback <= 1);

		AddInfo(FString::Printf(TEXT("%s задержка ввода %d. Сверок: %d, расхождений: %d. Откатов: %d, средний %.2f кадра, максимальный %d. Ожиданий соперника: %d тиков из %d. Пакетов потеряно: %d из %d"),
			*Who, Net.InputDelay, Total.Checkpoints, Total.Mismatches, Total.Rollbacks, AvgRollback, Total.MaxRollback,
			Total.Stalls, Total.Frames + Total.Stalls, Total.Lost, Total.Sent));
	}

	// Цена худшего отката: восстановить состояние и пересчитать 8 кадров (бюджет ТЗ — 4 мс).
	{
		const Fc::MatchData Data = World.Data(0, NumFighters > 1 ? 1 : 0, true);
		const FInputTape Tape = MakeTape(0xFEEDu, 600);
		Fc::MatchState S, Saved;
		Fc::InitMatch(S, Fc::kStartDistance, 60, 0);
		for (int32 F = 0; F < 300; ++F) Fc::Step(S, Data, Tape.P[0][F], Tape.P[1][F]);
		Fc::SaveState(S, Saved);

		const int32 Reps = 20000;
		uint64 Sink = 0;
		const double T0 = FPlatformTime::Seconds();
		for (int32 R = 0; R < Reps; ++R)
		{
			Fc::LoadState(S, Saved);
			Fc::MatchState Snap;
			for (int32 K = 0; K < Fc::kMaxRollback; ++K)
			{
				Fc::SaveState(S, Snap);
				Fc::Step(S, Data, Tape.P[0][300 + K], Tape.P[1][300 + K]);
			}
			Sink += (uint64)S.Frame;
		}
		const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0 / Reps;
		TestTrue(TEXT("пересчёт 8 кадров укладывается в 4 мс"), Ms < 4.0 && Sink != 0);
		AddInfo(FString::Printf(TEXT("Худший откат (восстановление + 8 кадров с сохранением каждого): %.5f мс при бюджете 4 мс"), Ms));
	}

	return true;
}
