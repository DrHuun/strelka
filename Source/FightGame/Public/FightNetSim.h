// Имитатор плохой сети (ТЗ, раздел 14): задержка, джиттер, потери. Один экземпляр — одно направление.
// Случайность здесь допустима: это транспорт, а не логика боя. Генератор свой и с фиксированным зерном,
// чтобы тесты повторялись.
#pragma once

#include "CoreMinimal.h"
#include "FcRollback.h"

struct FFightNetSim
{
	int32 DelayFrames = 3;      // задержка в одну сторону, кадры (3 кадра = 50 мс, то есть пинг 100 мс)
	int32 JitterFrames = 1;     // случайная добавка 0..Jitter
	int32 LossPermille = 10;    // потери, десятые доли процента (10 = 1%)
	uint32 Seed = 0x5EED1234u;

	int32 Sent = 0;
	int32 Lost = 0;

	void Reset(uint32 InSeed)
	{
		Queue.Reset();
		Seed = InSeed;
		Sent = Lost = 0;
	}

	void Send(int32 NowTick, const Fc::RbPacket& Packet)
	{
		++Sent;
		if ((int32)(Rand() % 1000) < LossPermille)
		{
			++Lost;
			return;
		}
		FItem& Item = Queue.AddDefaulted_GetRef();
		Item.DueTick = NowTick + DelayFrames + (JitterFrames > 0 ? (int32)(Rand() % (uint32)(JitterFrames + 1)) : 0);
		Item.Packet = Packet;
	}

	// Отдаёт всё, что «дошло» к этому тику. Пакеты могут прийти не по порядку — как в настоящем UDP.
	template <typename FnType>
	void Deliver(int32 NowTick, FnType&& Fn)
	{
		for (int32 I = 0; I < Queue.Num(); )
		{
			if (Queue[I].DueTick <= NowTick)
			{
				Fn(Queue[I].Packet);
				Queue.RemoveAt(I);
			}
			else ++I;
		}
	}

private:
	struct FItem
	{
		int32 DueTick = 0;
		Fc::RbPacket Packet;
	};

	uint32 Rand()
	{
		Seed = Seed * 1664525u + 1013904223u;
		return Seed >> 8;
	}

	TArray<FItem> Queue;
};
