#include "FightGameMode.h"
#include "FightCameraActor.h"
#include "FightPlayerController.h"
#include "FighterActor.h"
#include "SFightTrainingHud.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameMapsSettings.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogFight, Log, All);

namespace
{
	const double kStepSeconds = 1.0 / Fc::kTickRate;
	const int32 kMaxStepsPerTick = 4;
	const int32 kKoResetFrames = 150;

	const TCHAR* StateName(int32 State)
	{
		switch (State)
		{
		case Fc::St_Idle:      return TEXT("стоит");
		case Fc::St_Crouch:    return TEXT("сидит");
		case Fc::St_Dash:      return TEXT("рывок");
		case Fc::St_Backdash:  return TEXT("бэкдэш");
		case Fc::St_Sidestep:  return TEXT("сайдстеп");
		case Fc::St_Attack:    return TEXT("атака");
		case Fc::St_HitStun:   return TEXT("оглушён ударом");
		case Fc::St_BlockStun: return TEXT("в блоке");
		case Fc::St_Air:       return TEXT("подброшен");
		case Fc::St_Down:      return TEXT("лежит");
		case Fc::St_ThrowHold: return TEXT("держит захват");
		case Fc::St_Thrown:    return TEXT("в захвате");
		case Fc::St_Recover:   return TEXT("восстановление");
		case Fc::St_KO:        return TEXT("нокаут");
		default:               return TEXT("?");
		}
	}

	const TCHAR* ResultName(int32 Result)
	{
		switch (Result)
		{
		case Fc::Hr_Block:      return TEXT("блок");
		case Fc::Hr_Hit:        return TEXT("попадание");
		case Fc::Hr_Counter:    return TEXT("КОНТРХИТ");
		case Fc::Hr_Throw:      return TEXT("бросок");
		case Fc::Hr_ThrowBreak: return TEXT("вырыв");
		default:                return TEXT("мимо");
		}
	}

	FString EffectOrAdvantage(int32 Effect, int32 Advantage)
	{
		if (Effect == Fc::Fx_Launch) return TEXT("подброс");
		if (Effect == Fc::Fx_Knockdown) return TEXT("нокдаун");
		return FString::Printf(TEXT("%+d"), Advantage);
	}

	void DrawCapsule(const UWorld* World, const Fc::Capsule& C, const FColor& Color, float Thickness)
	{
		const FVector A = AFighterActor::ToWorld(C.A.X, C.A.Y, C.A.Z);
		const FVector B = AFighterActor::ToWorld(C.B.X, C.B.Y, C.B.Z);
		const float Radius = C.R * 0.1f;
		const FVector Axis = B - A;
		const FQuat Rotation = Axis.IsNearlyZero() ? FQuat::Identity : FRotationMatrix::MakeFromZ(Axis).ToQuat();
		DrawDebugCapsule(World, (A + B) * 0.5f, Axis.Size() * 0.5f + Radius, Radius, Rotation, Color, false, -1.f, 0, Thickness);
	}
}

AFightGameMode::AFightGameMode()
{
	PrimaryActorTick.bCanEverTick = true;
	PlayerControllerClass = AFightPlayerController::StaticClass();
	DefaultPawnClass = nullptr; // бойцами управляет симуляция, пешки не нужны
	HUDClass = nullptr;
	FMemory::Memzero(State);
}

// ---------------------------------------------------------------------------- запуск

void AFightGameMode::BeginPlay()
{
	Super::BeginPlay();

	Moves.LoadFighter(TEXT("Sanya"), LoadErrors);
	for (const FString& Error : LoadErrors) UE_LOG(LogFight, Error, TEXT("Данные приёмов: %s"), *Error);
	UE_LOG(LogFight, Display, TEXT("Загружено приёмов: %d"), Moves.Set.Num);

	Fc::InitMatch(State);

	bDemo = FParse::Param(FCommandLine::Get(), TEXT("FightDemo"));
	DemoStartTime = FPlatformTime::Seconds();

	if (GEngine) GEngine->SetMaxFPS(60.f); // рендер не обязан быть 60, но так шаг симуляции ложится кадр в кадр

	SpawnStage();
	SetupPlayers();

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	for (int32 I = 0; I < 2; ++I)
	{
		Fighters[I] = GetWorld()->SpawnActor<AFighterActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		Fighters[I]->SetBaseColor(I == 0 ? FLinearColor(0.1f, 0.35f, 1.f) : FLinearColor(1.f, 0.15f, 0.1f));
	}
	FightCamera = GetWorld()->SpawnActor<AFightCameraActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	for (AFightPlayerController* PC : Controllers)
	{
		if (PC) PC->SetViewTarget(FightCamera);
	}

	if (UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
	{
		Hud = SNew(SFightTrainingHud).GameMode(this);
		Viewport->AddViewportWidgetContent(Hud.ToSharedRef(), 10);
	}

	UpdateActors(0.f, true);
	RefreshHudText();
}

void AFightGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (Hud.IsValid())
	{
		if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
		{
			Viewport->RemoveViewportWidgetContent(Hud.ToSharedRef());
		}
		Hud.Reset();
	}
	Super::EndPlay(EndPlayReason);
}

void AFightGameMode::SpawnStage()
{
	UWorld* World = GetWorld();

	// пол: плоскость 40 x 40 м
	if (AStaticMeshActor* Floor = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator))
	{
		UStaticMeshComponent* Mesh = Floor->GetStaticMeshComponent();
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Floor->SetActorScale3D(FVector(40.f, 40.f, 1.f));
		if (UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
		{
			UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Parent, Floor);
			Material->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.16f, 0.16f, 0.18f));
			Mesh->SetMaterial(0, Material);
		}
	}

	// свет: солнце + небо, без запекания
	if (ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector(0, 0, 1000), FRotator(-50.f, 35.f, 0.f)))
	{
		Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
	}
	World->SpawnActor<ASkyAtmosphere>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (ASkyLight* Sky = World->SpawnActor<ASkyLight>(FVector(0, 0, 500), FRotator::ZeroRotator))
	{
		USkyLightComponent* SkyComp = Sky->GetLightComponent();
		SkyComp->SetMobility(EComponentMobility::Movable);
		SkyComp->SetRealTimeCapture(true);
	}
}

void AFightGameMode::SetupPlayers()
{
	UWorld* World = GetWorld();

	// -TwoPads: первый геймпад — игрок 1 (вместе с клавиатурой), второй — игрок 2.
	// По умолчанию: клавиатура — игрок 1, первый геймпад — игрок 2.
	const bool bTwoPads = FParse::Param(FCommandLine::Get(), TEXT("TwoPads"));
	GetMutableDefault<UGameMapsSettings>()->bOffsetPlayerGamepadIds = !bTwoPads;

	if (UGameViewportClient* Viewport = World->GetGameViewport())
	{
		Viewport->SetForceDisableSplitscreen(true); // два игрока, один экран
	}

	Controllers[0] = Cast<AFightPlayerController>(World->GetFirstPlayerController());
	Controllers[1] = Cast<AFightPlayerController>(UGameplayStatics::GetPlayerController(this, 1));
	if (!Controllers[1])
	{
		Controllers[1] = Cast<AFightPlayerController>(UGameplayStatics::CreatePlayer(this, 1, true));
	}

	if (Controllers[0]) Controllers[0]->SetupFightInput(true, bTwoPads);
	if (Controllers[1]) Controllers[1]->SetupFightInput(false, true);
	if (!Controllers[1]) UE_LOG(LogFight, Warning, TEXT("Второй локальный игрок не создан — игрок 2 будет манекеном"));
}

void AFightGameMode::ResetMatch()
{
	Fc::InitMatch(State);
	KoFrames = 0;
	SeenEvents = 0;
	LastUse[0] = FLastUse();
	LastUse[1] = FLastUse();
}

// ---------------------------------------------------------------------------- кадр

void AFightGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	HandleTrainingKeys();

	// Фиксированный шаг. DeltaSeconds решает только, СКОЛЬКО кадров симуляции пора посчитать;
	// в саму симуляцию время не попадает — она шагает ровно на 1/60 с за вызов.
	int32 Steps = 0;
	if (FMath::Abs((double)DeltaSeconds - kStepSeconds) < kStepSeconds * 0.2)
	{
		Steps = 1; // рендер идёт на 60 FPS: кадр в кадр, без дрожания накопителя
		Accumulator = 0.0;
	}
	else
	{
		Accumulator += DeltaSeconds;
		while (Accumulator >= kStepSeconds && Steps < kMaxStepsPerTick)
		{
			Accumulator -= kStepSeconds;
			++Steps;
		}
		if (Accumulator > kStepSeconds) Accumulator = 0.0; // длинный фриз не догоняем
	}

	for (int32 I = 0; I < Steps; ++I) StepSimulation();

	UpdateActors(DeltaSeconds, false);
	DrawDebug();
	RefreshHudText();
	if (bDemo) TickDemo();
}

void AFightGameMode::HandleTrainingKeys()
{
	const AFightPlayerController* PC0 = Controllers[0];
	const AFightPlayerController* PC1 = Controllers[1];

	const bool bToggleBoxes = PC0 && PC0->WasInputKeyJustPressed(EKeys::One);
	const bool bReset = (PC0 && (PC0->WasInputKeyJustPressed(EKeys::Two) || PC0->WasInputKeyJustPressed(EKeys::Gamepad_Special_Right)))
		|| (PC1 && PC1->WasInputKeyJustPressed(EKeys::Gamepad_Special_Right));
	const bool bDummy = (PC0 && (PC0->WasInputKeyJustPressed(EKeys::Three) || PC0->WasInputKeyJustPressed(EKeys::Gamepad_Special_Left)))
		|| (PC1 && PC1->WasInputKeyJustPressed(EKeys::Gamepad_Special_Left));

	if (bToggleBoxes) bShowHitboxes = !bShowHitboxes;
	if (bDummy) DummyMode = (DummyMode + 1) % 3;
	if (bReset) ResetMatch();
}

void AFightGameMode::StepSimulation()
{
	uint32 In0 = Controllers[0] ? Controllers[0]->PollInputMask() : 0;
	uint32 In1 = Controllers[1] ? Controllers[1]->PollInputMask() : 0;

	if (bDemo)
	{
		++DemoFrame;
		In0 = DemoInput(0);
		In1 = DemoInput(1);
	}

	// манекен: игрок 2 справа, его «назад» — вправо по экрану
	State.F[1].NoGuard = (DummyMode == 1 || bDemo) ? 1 : 0;
	if (DummyMode == 1) In1 = 0;
	if (DummyMode == 2) In1 = Fc::In_Down | Fc::In_Right;

	Fc::Step(State, Moves.Set, In0, In1);
	ObserveFrameData();

	if (CounterFlashFrames > 0) --CounterFlashFrames;
	if (SparkFrames > 0) --SparkFrames;

	if (State.RoundOver && ++KoFrames >= kKoResetFrames) ResetMatch();
}

void AFightGameMode::ObserveFrameData()
{
	if (State.EventCount != SeenEvents)
	{
		SeenEvents = State.EventCount;
		const int32 A = State.EventAttacker;
		FLastUse& Use = LastUse[A];
		Use.MoveIdx = State.F[A].LastMoveIdx;
		Use.Result = State.EventResult;
		Use.HitFrame = State.EventFrame;
		Use.Damage = State.EventDamage;
		Use.Startup = State.EventFrame - State.F[A].LastMoveStart + 1;
		Use.DefenderState = State.F[1 - A].State;
		Use.bPending = true;
		Use.bHasAdvantage = false;

		SparkLocation = AFighterActor::ToWorld(State.EventX, State.EventY, State.EventZ);
		SparkResult = State.EventResult;
		SparkFrames = 10;
		if (State.EventResult == Fc::Hr_Counter) CounterFlashFrames = 45;
	}

	for (int32 A = 0; A < 2; ++A)
	{
		FLastUse& Use = LastUse[A];
		if (!Use.bPending) continue;
		const Fc::Fighter& Att = State.F[A];
		const Fc::Fighter& Def = State.F[1 - A];
		if (Fc::IsActionable(Att) && Fc::IsActionable(Def) && Att.ActionableSince > Use.HitFrame && Def.ActionableSince > Use.HitFrame)
		{
			Use.Advantage = Def.ActionableSince - Att.ActionableSince;
			Use.bHasAdvantage = true;
			Use.bPending = false;
		}
	}
}

void AFightGameMode::UpdateActors(float DeltaSeconds, bool bSnapCamera)
{
	for (int32 I = 0; I < 2; ++I)
	{
		if (Fighters[I]) Fighters[I]->UpdateFromState(State.F[I]);
	}
	if (FightCamera) FightCamera->UpdateFromState(State, DeltaSeconds, bSnapCamera);
}

// ---------------------------------------------------------------------------- отладочная отрисовка

void AFightGameMode::DrawDebug()
{
	const UWorld* World = GetWorld();

	// граница арены
	DrawDebugCircle(World, FVector(0, 0, 1), Fc::kArenaRadius * 0.1f, 96, FColor(90, 90, 90), false, -1.f, 0, 3.f, FVector(1, 0, 0), FVector(0, 1, 0), false);

	for (int32 I = 0; I < 2; ++I)
	{
		const Fc::Fighter& F = State.F[I];
		const FColor LimbColor = (I == 0) ? FColor(80, 150, 255) : FColor(255, 90, 70);

		if (F.State == Fc::St_Attack && F.MoveIdx >= 0)
		{
			const Fc::MoveDef& M = Moves.Set.Moves[F.MoveIdx];
			const int32 LastActive = M.Startup + M.Active - 1;
			for (int32 H = 0; H < M.NumHitboxes; ++H)
			{
				// «Конечность»-заглушка: линия, которая выезжает за стартап и убирается за восстановление.
				Fc::Capsule Full;
				const int32 RefFrame = (M.Hitboxes[H].FromFrame > 0) ? M.Hitboxes[H].FromFrame : M.Startup;
				if (Fc::GetHitbox(F, M, H, RefFrame, Full))
				{
					float T = 1.f;
					if (F.MoveFrame < M.Startup) T = (float)F.MoveFrame / (float)M.Startup;
					else if (F.MoveFrame > LastActive && M.Recovery > 0) T = 1.f - (float)(F.MoveFrame - LastActive) / (float)M.Recovery;
					const FVector A = AFighterActor::ToWorld(Full.A.X, Full.A.Y, Full.A.Z);
					const FVector B = AFighterActor::ToWorld(Full.B.X, Full.B.Y, Full.B.Z);
					DrawDebugLine(World, A, FMath::Lerp(A, B, FMath::Clamp(T, 0.f, 1.f)), LimbColor, false, -1.f, 0, 7.f);
				}

				// хитбокс: красный на активных кадрах
				Fc::Capsule Hit;
				if (bShowHitboxes && Fc::GetHitbox(F, M, H, F.MoveFrame, Hit))
				{
					DrawCapsule(World, Hit, M.Level == Fc::Lv_Throw ? FColor::Magenta : FColor::Red, 2.5f);
				}
			}
		}

		if (bShowHitboxes)
		{
			// хёртбокс: зелёный; жёлтый — пока боец в ударе (контрхит); серый — неуязвим
			FColor HurtColor = FColor::Green;
			if (F.State == Fc::St_Attack) HurtColor = FColor::Yellow;
			if (F.State == Fc::St_Down || F.State == Fc::St_KO || F.State == Fc::St_Thrown || F.State == Fc::St_ThrowHold) HurtColor = FColor(120, 120, 120);
			DrawCapsule(World, Fc::GetHurtbox(F), HurtColor, 1.f);

			// push-box
			if (F.State != Fc::St_Air && F.State != Fc::St_Down && F.State != Fc::St_KO)
			{
				DrawDebugCircle(World, AFighterActor::ToWorld(F.X, F.Y, 20), Fc::kPushRadius * 0.1f, 32, FColor(0, 200, 255), false, -1.f, 0, 1.f, FVector(1, 0, 0), FVector(0, 1, 0), false);
			}
		}
	}

	// искра попадания
	if (SparkFrames > 0)
	{
		const FColor Color = (SparkResult == Fc::Hr_Block) ? FColor(140, 200, 255) : (SparkResult == Fc::Hr_Counter ? FColor::Red : FColor::Orange);
		DrawDebugSphere(World, SparkLocation, 6.f + 2.f * (10 - SparkFrames), 10, Color, false, -1.f, 0, 2.f);
	}
}

// ---------------------------------------------------------------------------- текст тренировки

FString AFightGameMode::DescribePlayer(int32 Player) const
{
	const Fc::Fighter& F = State.F[Player];
	const Fc::Fighter& Other = State.F[1 - Player];
	FString Out;

	Out += FString::Printf(TEXT("ИГРОК %d — Саня      Здоровье: %d / %d\n"), Player + 1, F.Health, Fc::kMaxHealth);
	Out += FString::Printf(TEXT("Состояние: %s"), StateName(F.State));
	if (F.State == Fc::St_Attack && F.MoveIdx >= 0)
	{
		const Fc::MoveDef& M = Moves.Set.Moves[F.MoveIdx];
		const TCHAR* Phase = (F.MoveFrame < M.Startup) ? TEXT("стартап") : (F.MoveFrame <= M.Startup + M.Active - 1 ? TEXT("АКТИВНЫЙ") : TEXT("восстановление"));
		Out += FString::Printf(TEXT("   кадр приёма: %d / %d (%s)"), F.MoveFrame, Fc::MoveTotalFrames(M), Phase);
	}
	else if (F.Stun > 0)
	{
		Out += FString::Printf(TEXT("   осталось кадров: %d"), F.Stun);
	}
	Out += TEXT("\n");

	if (F.LastMoveIdx >= 0 && Moves.Rows.IsValidIndex(F.LastMoveIdx))
	{
		const FFightMoveRow& Row = Moves.Rows[F.LastMoveIdx];
		const Fc::MoveDef& M = Moves.Set.Moves[F.LastMoveIdx];
		Out += FString::Printf(TEXT("Последний приём: %s %s [%s] %s, урон %d\n"), *Moves.Ids[F.LastMoveIdx], *Row.Name, *Row.Input, *Row.Level, Row.Damage);
		if (M.Level == Fc::Lv_Throw)
		{
			Out += FString::Printf(TEXT("  данные: стартап %d, вырыв кнопкой %d, окно %d кадров\n"), Row.Startup, Row.BreakButton, Fc::kThrowBreakWindow);
		}
		else
		{
			Out += FString::Printf(TEXT("  данные: стартап %d | на блоке %+d | на попадании %s | на контре %s\n"),
				Row.Startup, Row.OnBlock, *EffectOrAdvantage(M.HitEffect, Row.OnHit), *EffectOrAdvantage(M.CHEffect, Row.OnCH));
		}

		const FLastUse& Use = LastUse[Player];
		if (Use.MoveIdx == F.LastMoveIdx && F.LastHitResult != Fc::Hr_None)
		{
			FString Fact = FString::Printf(TEXT("  факт: %s"), ResultName(Use.Result));
			if (Use.Result == Fc::Hr_Block || Use.Result == Fc::Hr_Hit || Use.Result == Fc::Hr_Counter)
			{
				Fact += FString::Printf(TEXT(", стартап %d, урон %d"), Use.Startup, Use.Damage);
				if (Use.DefenderState == Fc::St_Air) Fact += TEXT(", подброс");
				else if (Use.DefenderState == Fc::St_Down || Use.DefenderState == Fc::St_KO) Fact += TEXT(", нокдаун");
				else if (Use.bHasAdvantage) Fact += FString::Printf(TEXT(", преимущество %+d"), Use.Advantage);
				else Fact += TEXT(", преимущество …");
			}
			else if (Use.Result == Fc::Hr_Throw)
			{
				Fact += FString::Printf(TEXT(", урон %d"), Use.Damage);
			}
			Out += Fact + TEXT("\n");
		}
		else
		{
			Out += TEXT("  факт: мимо\n");
		}
	}
	else
	{
		Out += TEXT("Последний приём: —\n");
	}

	if (Other.ComboDamage > 0)
	{
		Out += FString::Printf(TEXT("Комбо по сопернику: ударов %d, урон %d"), FMath::Max(Other.ComboHits, 1), Other.ComboDamage);
	}
	return Out;
}

void AFightGameMode::RefreshHudText()
{
	PlayerText[0] = FText::FromString(DescribePlayer(0));
	PlayerText[1] = FText::FromString(DescribePlayer(1));

	FString Center = FString::Printf(TEXT("ТРЕНИРОВКА\nкадр %d"), State.Frame);
	if (State.Hitstop > 0) Center += FString::Printf(TEXT("\nхитстоп %d"), State.Hitstop);
	if (CounterFlashFrames > 0) Center += TEXT("\nКОНТРА!");
	if (State.RoundOver) Center += TEXT("\nНОКАУТ!");
	for (const FString& Error : LoadErrors) Center += TEXT("\nОШИБКА ДАННЫХ: ") + Error;
	CenterText = FText::FromString(Center);

	static const TCHAR* DummyNames[3] = { TEXT("игрок 2 (геймпад); без ввода стоит и блокирует"), TEXT("стоит и не блокирует"), TEXT("сидит и блокирует низ") };
	HelpText = FText::FromString(FString::Printf(
		TEXT("Игрок 1: WASD — движение, U I J K — 1 2 3 4, Y — 1+2, H — 3+4      Игрок 2: геймпад (X Y A B — 1 2 3 4)\n")
		TEXT("[1] хитбоксы: %s      [2] / Start — сброс      [3] / Back — манекен: %s"),
		bShowHitboxes ? TEXT("вкл") : TEXT("выкл"), DummyNames[DummyMode]));
}

// ---------------------------------------------------------------------------- демо (-FightDemo)

// Записанный ввод для проверки сборки без человека: подойти, джеб, двойка, лаунчер и джаггл, бросок.
uint32 AFightGameMode::DemoInput(int32 Player) const
{
	if (Player == 1) return 0;
	const int32 F = DemoFrame;
	if (F >= 10 && F < 46) return Fc::In_Right;                            // подойти
	if (F >= 60 && F < 62) return Fc::In_1;                                // джеб
	if (F >= 110 && F < 112) return Fc::In_1;                              // двойка: 1 ...
	if (F >= 115 && F < 117) return Fc::In_2;                              // ... 2
	if (F >= 170 && F < 172) return Fc::In_Down | Fc::In_Right | Fc::In_2; // лаунчер d/f+2
	if (F >= 200 && F < 260 && (F % 6) < 2) return Fc::In_1;               // джаггл джебами
	if (F >= 330 && F < 350) return Fc::In_Right;
	if (F >= 360 && F < 362) return Fc::In_1 | Fc::In_3;                   // бросок 1+3
	if (F >= 430 && F < 432) return Fc::In_Up;                             // сайдстеп
	return 0;
}

void AFightGameMode::TickDemo()
{
	// Первые секунды движок компилирует шейдеры — снимки делаем по кадрам демо, а само демо стартует с задержкой.
	static const int32 ShotFrames[] = { 5, 61, 69, 185, 225, 375, 445 };
	static int32 NextShot = 0;

	const double Elapsed = FPlatformTime::Seconds() - DemoStartTime;
	float Delay = 20.f;
	FParse::Value(FCommandLine::Get(), TEXT("FightDemoDelay="), Delay);
	if (Elapsed < Delay)
	{
		DemoFrame = 0;
		ResetMatch();
		return;
	}

	if (NextShot < (int32)UE_ARRAY_COUNT(ShotFrames) && DemoFrame >= ShotFrames[NextShot])
	{
		const FString File = FPaths::ProjectSavedDir() / TEXT("Demo") / FString::Printf(TEXT("demo_%03d.png"), ShotFrames[NextShot]);
		FScreenshotRequest::RequestScreenshot(File, true, false);
		UE_LOG(LogFight, Display, TEXT("Демо: снимок %s (кадр симуляции %d)"), *File, State.Frame);
		++NextShot;
	}
	if (DemoFrame > 500)
	{
		FPlatformMisc::RequestExit(false);
	}
}
