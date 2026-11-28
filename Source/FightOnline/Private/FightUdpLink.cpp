#include "FightUdpLink.h"
#include "Common/UdpSocketBuilder.h"
#include "IPAddress.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace
{
	const uint32 kMagic = 0x53545231; // "STR1": заодно версия протокола
	const double kHelloInterval = 0.2;
	const double kLostAfterSeconds = 5.0;
}

FFightUdpLink::~FFightUdpLink()
{
	Close();
}

bool FFightUdpLink::OpenSocket(int32 Port)
{
	Close();
	Socket = FUdpSocketBuilder(TEXT("StrelkaMatch")).AsNonBlocking().AsReusable().BoundToPort(Port).WithReceiveBufferSize(256 * 1024).Build();
	if (!Socket)
	{
		State = EFightLinkState::Failed;
		return false;
	}
	Inbox.Reset();
	PacketsSent = PacketsReceived = 0;
	RemoteFrame = -1;
	RemoteTick = -1;
	RttFrames = 0;
	LastLocalTick = 0;
	LastHelloTime = -100.0;
	return true;
}

bool FFightUdpLink::Host(int32 Port, const FFightNetConfig& HostConfig)
{
	if (!OpenSocket(Port)) return false;
	bHost = true;
	Config = HostConfig;
	Remote.Reset();
	State = EFightLinkState::WaitingForGuest;
	return true;
}

bool FFightUdpLink::Join(const FString& Address, int32 Port, int32 MyFighter, uint64 DataHash)
{
	if (!OpenSocket(0)) return false; // свой порт — любой свободный
	bHost = false;
	Config = FFightNetConfig();
	Config.Fighter[1] = MyFighter;
	Config.DataHash = DataHash;

	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	Remote = Sockets->CreateInternetAddr();
	bool bValid = false;
	Remote->SetIp(*Address, bValid);
	Remote->SetPort(Port);
	if (!bValid)
	{
		State = EFightLinkState::Failed;
		return false;
	}
	State = EFightLinkState::Connecting;
	return true;
}

void FFightUdpLink::Close()
{
	if (Socket)
	{
		Socket->Close();
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
		Socket = nullptr;
	}
	State = EFightLinkState::Idle;
}

void FFightUdpLink::Send(FDatagram& Datagram)
{
	if (!Socket || !Remote.IsValid()) return;
	Datagram.Magic = kMagic;
	int32 Sent = 0;
	Socket->SendTo(reinterpret_cast<const uint8*>(&Datagram), sizeof(FDatagram), Sent, *Remote);
	++PacketsSent;
}

void FFightUdpLink::Pump(double NowSeconds)
{
	Now = NowSeconds;
	if (!Socket) return;

	// --- приём ---
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TSharedRef<FInternetAddr> From = Sockets->CreateInternetAddr();
	FDatagram In;
	int32 Read = 0;
	while (Socket->RecvFrom(reinterpret_cast<uint8*>(&In), sizeof(FDatagram), Read, *From))
	{
		if (Read != sizeof(FDatagram) || In.Magic != kMagic) continue; // чужой или битый пакет
		Handle(In, *From, Now);
	}

	// --- рукопожатие со стороны гостя ---
	if (State == EFightLinkState::Connecting && Now - LastHelloTime >= kHelloInterval)
	{
		LastHelloTime = Now;
		FDatagram Out;
		FMemory::Memzero(Out);
		Out.Type = T_Hello;
		Out.Config = Config;
		Send(Out);
	}

	if (State == EFightLinkState::Connected && Now - LastReceiveTime > kLostAfterSeconds)
	{
		State = EFightLinkState::Lost;
	}
}

void FFightUdpLink::Handle(const FDatagram& In, const FInternetAddr& From, double InNow)
{
	++PacketsReceived;
	LastReceiveTime = InNow;

	switch (In.Type)
	{
	case T_Hello:
	{
		if (!bHost || State == EFightLinkState::Connected) break;
		// первый, кто постучался, становится соперником
		if (!Remote.IsValid()) Remote = From.Clone();
		else if (!(*Remote == From)) break;

		FDatagram Out;
		FMemory::Memzero(Out);
		if (In.Config.DataHash != Config.DataHash)
		{
			Out.Type = T_Reject; // разные данные приёмов — детерминизм невозможен
			Send(Out);
			Remote.Reset();
			break;
		}
		Config.Fighter[1] = In.Config.Fighter[1];
		WelcomeStamp = InNow;
		Out.Type = T_Welcome;
		Out.Stamp = InNow;
		Out.Config = Config;
		Send(Out);
		break;
	}

	case T_Welcome:
	{
		if (bHost || State != EFightLinkState::Connecting) break;
		Config = In.Config;
		FDatagram Out;
		FMemory::Memzero(Out);
		Out.Type = T_Ready;
		Out.Stamp = In.Stamp;
		Send(Out);
		break;
	}

	case T_Ready:
	{
		if (!bHost || State != EFightLinkState::WaitingForGuest || !Remote.IsValid() || !(*Remote == From)) break;
		// Задержка ввода — авто по пингу (ТЗ: 0–3 кадра).
		RttMs = (float)((InNow - In.Stamp) * 1000.0);
		Config.InputDelay = (RttMs < 20.f) ? 1 : (RttMs < 100.f ? 2 : 3);
		State = EFightLinkState::Connected;
		break;
	}

	case T_Reject:
		if (!bHost) State = EFightLinkState::Rejected;
		break;

	case T_Input:
	{
		if (!Remote.IsValid() || !(*Remote == From)) break;
		if (!bHost && State == EFightLinkState::Connecting)
		{
			// хозяин начал матч: в пакете окончательные настройки, включая задержку ввода
			Config = In.Config;
			State = EFightLinkState::Connected;
		}
		if (State != EFightLinkState::Connected) break;

		Inbox.Add(In.Packet);
		if (In.Tick > RemoteTick)
		{
			RemoteTick = In.Tick;
			RemoteFrame = In.Frame;
			RemoteFrameTick = LastLocalTick;
		}
		// Пинг в кадрах: соперник вернул наш тик EchoTick, продержав его EchoHold своих тиков.
		if (In.EchoTick >= 0)
		{
			const int32 Rtt = LastLocalTick - In.EchoTick - In.EchoHold;
			if (Rtt >= 0) RttFrames = (RttFrames * 3 + Rtt + 2) / 4; // сглаживание
		}
		break;
	}

	default:
		break;
	}
}

void FFightUdpLink::SendInput(const Fc::RbPacket& Packet, int32 LocalFrame, int32 LocalTick)
{
	LastLocalTick = LocalTick;
	if (State != EFightLinkState::Connected) return;
	FDatagram Out;
	FMemory::Memzero(Out);
	Out.Type = T_Input;
	Out.Frame = LocalFrame;
	Out.Tick = LocalTick;
	Out.EchoTick = RemoteTick;
	Out.EchoHold = (RemoteTick >= 0) ? (LocalTick - RemoteFrameTick) : 0;
	Out.Config = Config;
	Out.Packet = Packet;
	Send(Out);
}

bool FFightUdpLink::PopInput(Fc::RbPacket& OutPacket)
{
	if (Inbox.Num() == 0) return false;
	OutPacket = Inbox[0];
	Inbox.RemoveAt(0);
	return true;
}

int32 FFightUdpLink::EstimateRemoteFrame(int32 LocalTick) const
{
	if (RemoteFrame < 0) return -1;
	// последний известный кадр соперника + сколько прошло с тех пор + половина пинга на дорогу
	return RemoteFrame + (LocalTick - RemoteFrameTick) + RttFrames / 2;
}

FString FFightUdpLink::GetStatusText() const
{
	switch (State)
	{
	case EFightLinkState::WaitingForGuest: return TEXT("жду соперника");
	case EFightLinkState::Connecting:      return TEXT("подключаюсь");
	case EFightLinkState::Connected:       return FString::Printf(TEXT("соединение есть, пинг ~%d мс"), RttFrames * 1000 / 60);
	case EFightLinkState::Rejected:        return TEXT("отказ: данные приёмов у игроков разные");
	case EFightLinkState::Lost:            return TEXT("соединение потеряно");
	case EFightLinkState::Failed:          return TEXT("не удалось открыть порт или адрес неверен");
	default:                               return TEXT("нет соединения");
	}
}
