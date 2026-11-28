// Прямое UDP-соединение двух игроков для матча с откатом.
//
// Рукопожатие:
//   гость  -> HELLO   (мой боец, хэш данных приёмов)        — повторяет, пока не ответят
//   хозяин -> WELCOME (бойцы, правила, арена, метка времени) — на каждый HELLO
//   гость  -> READY   (эхо метки)                            — на каждый WELCOME
//   хозяин: по READY меряет пинг, выбирает задержку ввода и начинает матч
//   гость:  начинает матч по первому пакету ввода (в нём те же настройки)
//
// Дальше обе стороны каждый тик шлют пакет ввода сессии отката. В каждом пакете — номер своего кадра
// и эхо кадра соперника: по ним, без общих часов, считаются пинг и то, кто из двоих убежал вперёд.
#pragma once

#include "CoreMinimal.h"
#include "FcRollback.h"

class FSocket;
class FInternetAddr;

/** Настройки матча. Их задаёт хозяин и пересылает гостю. Только int32 — пакет шлётся как есть. */
struct FFightNetConfig
{
	int32 Fighter[2] = { 0, 0 };  // боец игрока 1 (хозяин) и игрока 2 (гость)
	int32 RoundSeconds = 60;
	int32 RoundsToWin = 2;
	int32 ArenaKind = 0;
	int32 InputDelay = 2;
	uint64 DataHash = 0;          // хэш данных приёмов: при несовпадении матч не начнётся
};

enum class EFightLinkState : uint8 { Idle, WaitingForGuest, Connecting, Connected, Rejected, Lost, Failed };

class FIGHTONLINE_API FFightUdpLink
{
public:
	~FFightUdpLink();

	bool Host(int32 Port, const FFightNetConfig& HostConfig);
	bool Join(const FString& Address, int32 Port, int32 MyFighter, uint64 DataHash);
	void Close();

	/** Принять всё, что пришло, и продвинуть рукопожатие. Вызывать каждый кадр. */
	void Pump(double NowSeconds);

	EFightLinkState GetState() const { return State; }
	bool IsConnected() const { return State == EFightLinkState::Connected; }
	bool IsHost() const { return bHost; }
	const FFightNetConfig& GetConfig() const { return Config; }
	FString GetStatusText() const;

	/** Отправить пакет ввода. LocalFrame — сколько кадров посчитано у нас. */
	void SendInput(const Fc::RbPacket& Packet, int32 LocalFrame, int32 LocalTick);
	/** Забрать очередной пришедший пакет ввода. */
	bool PopInput(Fc::RbPacket& OutPacket);

	// --- синхронизация скорости (в кадрах, без общих часов) ---
	int32 GetRttFrames() const { return RttFrames; }
	/** Оценка того, какой кадр сейчас у соперника; -1 — пока неизвестно. */
	int32 EstimateRemoteFrame(int32 LocalTick) const;

	int32 PacketsSent = 0;
	int32 PacketsReceived = 0;

private:
	enum EType : int32 { T_Hello = 1, T_Welcome, T_Ready, T_Reject, T_Input };

	struct FDatagram
	{
		uint32 Magic;
		int32 Type;
		int32 Frame;        // сколько кадров посчитано у отправителя
		int32 Tick;         // его счётчик тиков (идёт и тогда, когда кадр пропущен)
		int32 EchoTick;     // последний наш тик, который отправитель получил
		int32 EchoHold;     // сколько своих тиков он его продержал
		double Stamp;
		FFightNetConfig Config;
		Fc::RbPacket Packet;
	};

	bool OpenSocket(int32 Port);
	void Send(FDatagram& Datagram);
	void Handle(const FDatagram& In, const FInternetAddr& From, double Now);

	FSocket* Socket = nullptr;
	TSharedPtr<FInternetAddr> Remote;
	EFightLinkState State = EFightLinkState::Idle;
	bool bHost = false;
	FFightNetConfig Config;

	double Now = 0.0;
	double LastHelloTime = -100.0;
	double LastReceiveTime = 0.0;
	double WelcomeStamp = 0.0;
	float RttMs = 0.f;

	TArray<Fc::RbPacket> Inbox;
	int32 LastLocalTick = 0;
	int32 RemoteFrame = -1;       // последний кадр соперника из пакета
	int32 RemoteTick = -1;        // и его тик — чтобы вернуть эхом
	int32 RemoteFrameTick = 0;    // на каком нашем тике он пришёл
	int32 RttFrames = 0;
};
