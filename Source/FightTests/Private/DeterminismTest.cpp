// Автотест 1: детерминизм.
// Одна и та же запись ввода прогоняется дважды — хэш состояния сверяется каждые 60 кадров.
// Третий прогон делает откаты (сохранил -> ушёл вперёд с чужим вводом -> восстановил), как будет делать сеть.
// Матчи идут по боевым правилам (раунды по 60 с, до 2 побед) в закрытой арене, пары бойцов чередуются.
#include "Misc/AutomationTest.h"
#include "HAL/PlatformTime.h"
#include "FightTestUtil.h"

using namespace FightTest;

namespace
{
	struct FRunStats
	{
		int32 Hits = 0;
		int32 Rounds = 0;
		int32 Matches = 0;
		int32 WallSplats = 0;
		int32 SpinFrames = 0;
		int32 GroundFrames = 0; // подъёмы и перекаты
	};

	// bRollback: каждые 23 кадра сохраняем состояние, считаем 8 кадров с «неверным» вводом и откатываемся.
	void RunTape(const Fc::MatchData& Data, const FInputTape& Tape, bool bRollback, TArray<uint64>& OutHashes, FRunStats& Stats)
	{
		Fc::MatchState S;
		Fc::InitMatch(S, Fc::kStartDistance, 60, 2);
		const int32 Num = Tape.P[0].Num();
		for (int32 Frame = 0; Frame < Num; ++Frame)
		{
			if (bRollback && Frame % 23 == 0)
			{
				Fc::MatchState Saved;
				Fc::SaveState(S, Saved);
				for (int32 K = 0; K < 8; ++K) Fc::Step(S, Data, (uint32)(~Tape.P[0][Frame]) & 0x1FF, Fc::In_1 | Fc::In_Left);
				Fc::LoadState(S, Saved);
			}

			const int32 EventsBefore = S.EventCount;
			const int32 RoundBefore = S.Round;
			Fc::Step(S, Data, Tape.P[0][Frame], Tape.P[1][Frame]);
			if (S.EventCount != EventsBefore)
			{
				Stats.Hits++;
				if (S.EventResult == Fc::Hr_WallSplat) Stats.WallSplats++;
			}
			if (S.Round != RoundBefore) Stats.Rounds++;
			for (int32 I = 0; I < 2; ++I)
			{
				if (S.F[I].State == Fc::St_Spin) Stats.SpinFrames++;
				if (S.F[I].State == Fc::St_GetUp || S.F[I].State == Fc::St_Roll) Stats.GroundFrames++;
			}

			if ((Frame + 1) % 60 == 0) OutHashes.Add(Fc::HashState(S));

			// матч закончился — начинаем следующий (зависит только от состояния, значит, тоже часть записи)
			if (S.Phase == Fc::Ph_MatchOver)
			{
				Fc::InitMatch(S, Fc::kStartDistance, 60, 2);
				Stats.Matches++;
			}
		}
	}
}

namespace
{
	bool RunDeterminism(FAutomationTestBase& Test, int32 NumTapes, int32 FramesPerTape)
	{
	FWorld World;
	TArray<FString> Errors;
	if (!World.Load(Errors))
	{
		Test.AddError(TEXT("Не загрузился ростер"));
		return false;
	}
	for (const FString& E : Errors) Test.AddError(E);
	const int32 NumFighters = World.Roster.Fighters.Num();

	int32 Mismatches = 0;
	FRunStats Total;
	uint64 LastHash = 0;

	for (int32 M = 0; M < NumTapes; ++M)
	{
		// пары бойцов чередуются: Саня–Саня, Саня–Тамара, Тамара–Саня, Тамара–Тамара...
		// ...и арены тоже: закрытая с разрушаемой стеной и второй зоной, «Живой круг», обычная закрытая
		const int32 P1 = M % NumFighters, P2 = (M / NumFighters) % NumFighters;
		const Fc::MatchData Data = (M % 3 == 0) ? World.DataIn(P1, P2, World.BoxBreak, &World.Zone2)
			: (M % 3 == 1 ? World.DataIn(P1, P2, World.Crowd) : World.Data(P1, P2, true));
		const FInputTape Tape = MakeTape(0xC0FFEE00u + (uint32)M * 7919u, FramesPerTape);
		TArray<uint64> A, B, C;
		FRunStats StatsA, StatsB, StatsC;
		RunTape(Data, Tape, false, A, StatsA);
		RunTape(Data, Tape, false, B, StatsB);
		RunTape(Data, Tape, true, C, StatsC);

		if (A != B)
		{
			++Mismatches;
			Test.AddError(FString::Printf(TEXT("Запись %d: повторный прогон дал другой хэш"), M));
		}
		if (A != C)
		{
			++Mismatches;
			Test.AddError(FString::Printf(TEXT("Запись %d: прогон с откатами дал другой хэш (состояние восстанавливается не полностью)"), M));
		}
		Total.Hits += StatsA.Hits;
		Total.Rounds += StatsA.Rounds;
		Total.Matches += StatsA.Matches;
		Total.WallSplats += StatsA.WallSplats;
		Total.SpinFrames += StatsA.SpinFrames;
		Total.GroundFrames += StatsA.GroundFrames;
		LastHash = A.Last();
	}

	// Тест не должен быть пустым: в записях обязаны случаться удары, раунды и законченные матчи.
	Test.TestTrue(TEXT("в записях есть попадания"), Total.Hits > NumTapes);
	Test.TestTrue(TEXT("в записях есть смены раундов"), Total.Rounds > 0);
	Test.TestTrue(TEXT("в записях есть законченные матчи"), Total.Matches > 0);
	Test.TestTrue(TEXT("в записях есть подъёмы и перекаты"), Total.GroundFrames > 0);
	Test.TestEqual(TEXT("расхождений хэша"), Mismatches, 0);

	// Цена сохранения состояния (цель ТЗ — меньше 0,1 мс).
	Fc::MatchState S, Copy;
	Fc::InitMatch(S);
	const int32 Reps = 100000;
	const double T0 = FPlatformTime::Seconds();
	for (int32 I = 0; I < Reps; ++I)
	{
		S.Frame = I;
		Fc::SaveState(S, Copy);
	}
	const double SaveMs = (FPlatformTime::Seconds() - T0) * 1000.0 / Reps;
	Test.TestTrue(TEXT("сохранение состояния быстрее 0,1 мс"), SaveMs < 0.1 && Copy.Frame == Reps - 1);

	Test.AddInfo(FString::Printf(TEXT("Записей: %d x %d кадров, сверок хэша: %d на прогон. Событий попаданий: %d, раундов: %d, матчей: %d, вмазок: %d, кадров Подкрута: %d, кадров подъёма/переката: %d. sizeof(MatchState) = %d байт, сохранение = %.6f мс. Хэш последней записи: %016llX"),
		NumTapes, FramesPerTape, FramesPerTape / 60, Total.Hits, Total.Rounds, Total.Matches, Total.WallSplats, Total.SpinFrames, Total.GroundFrames,
		(int32)sizeof(Fc::MatchState), SaveMs, LastHash));
	return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrelkaDeterminismTest, "Strelka.FightCore.Determinism",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FStrelkaDeterminismTest::RunTest(const FString& Parameters)
{
	return RunDeterminism(*this, 200, 90 * 60); // полторы минуты боя на запись
}

// Критерий приёмки раздела 19: 10 000 записанных матчей воспроизводятся с совпадением хэша в 100% случаев.
// Каждая запись — минута боя по боевым правилам; прогоняется дважды и третий раз с откатами.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrelkaDeterminism10kTest, "Strelka.Acceptance.Determinism10k",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FStrelkaDeterminism10kTest::RunTest(const FString& Parameters)
{
	return RunDeterminism(*this, 10000, 60 * 60);
}
