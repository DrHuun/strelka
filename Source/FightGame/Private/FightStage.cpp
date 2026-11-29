// Визуал арен (ТЗ, разделы 9 и 10): декорации из примитивов, свет и туман под настроение каждой арены,
// вспышки и тряска камеры при ударах. Ассетов нет: только базовые фигуры движка и источники света.
// Это оформление — на бой оно не влияет: симуляция знает только схему стен.
#include "FightGameMode.h"
#include "FightCameraActor.h"
#include "FighterActor.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PointLight.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/PackageName.h"
#include "Sound/SoundBase.h"

namespace
{
	struct FStageKit
	{
		UWorld* World = nullptr;
		UStaticMesh* Cube = nullptr;
		UStaticMesh* Cylinder = nullptr;
		UMaterialInterface* Base = nullptr;
		TArray<TObjectPtr<AActor>>* Out = nullptr;

		// Коробка: центр основания в Location (см), размеры в сантиметрах.
		AActor* Shape(UStaticMesh* Mesh, const FVector& Location, const FVector& SizeCm, const FLinearColor& Color, float Yaw = 0.f) const
		{
			AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(Location + FVector(0, 0, SizeCm.Z * 0.5f), FRotator(0.f, Yaw, 0.f));
			if (!Actor) return nullptr;
			UStaticMeshComponent* Comp = Actor->GetStaticMeshComponent();
			Comp->SetMobility(EComponentMobility::Movable);
			Comp->SetStaticMesh(Mesh);
			Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Actor->SetActorScale3D(SizeCm / 100.f);
			if (Base)
			{
				UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Base, Actor);
				Material->SetVectorParameterValue(TEXT("Color"), Color);
				Comp->SetMaterial(0, Material);
			}
			Out->Add(Actor);
			return Actor;
		}
		AActor* Box(const FVector& Location, const FVector& SizeCm, const FLinearColor& Color, float Yaw = 0.f) const { return Shape(Cube, Location, SizeCm, Color, Yaw); }

		// Фонарь: столб и тёплый свет натриевой лампы (раздел 10: оранжевые фонари).
		void Lamp(const FVector& Location, const FLinearColor& LightColor, float Intensity, float HeightCm = 520.f) const
		{
			Shape(Cylinder, Location, FVector(14.f, 14.f, HeightCm), FLinearColor(0.08f, 0.08f, 0.09f));
			Box(Location + FVector(0, 0, HeightCm), FVector(60.f, 24.f, 12.f), FLinearColor(0.9f, 0.6f, 0.25f));
			if (APointLight* Light = World->SpawnActor<APointLight>(Location + FVector(0, 0, HeightCm - 20.f), FRotator::ZeroRotator))
			{
				UPointLightComponent* Comp = Light->PointLightComponent;
				Comp->SetMobility(EComponentMobility::Movable);
				Comp->SetLightColor(LightColor);
				Comp->SetIntensityUnits(ELightUnits::Candelas);
				Comp->SetIntensity(Intensity);
				Comp->SetAttenuationRadius(1700.f);
				Comp->SetCastShadows(false); // много фонарей — тени только от солнца
				Out->Add(Light);
			}
		}
	};

	const FLinearColor kSodium(1.f, 0.62f, 0.25f);
}

void AFightGameMode::BuildScenery()
{
	FStageKit Kit;
	Kit.World = GetWorld();
	Kit.Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Kit.Cylinder = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	Kit.Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));

	// ---------------- 0. Гаражный кооператив «Мотор»: сумерки ----------------
	Kit.Out = &SceneryGarages;
	{
		static const FLinearColor Doors[4] = { FLinearColor(0.25f, 0.07f, 0.05f), FLinearColor(0.07f, 0.18f, 0.12f), FLinearColor(0.1f, 0.14f, 0.28f), FLinearColor(0.3f, 0.22f, 0.08f) };
		const float Ring = 1420.f; // за стенами второй зоны (11 м)
		for (int32 Side = 0; Side < 4; ++Side)
		{
			const float Yaw = Side * 90.f;
			const FVector Out = FRotator(0.f, Yaw, 0.f).RotateVector(FVector(1, 0, 0));
			const FVector Along = FRotator(0.f, Yaw, 0.f).RotateVector(FVector(0, 1, 0));
			for (int32 I = -4; I <= 4; ++I)
			{
				const FVector Base = Out * Ring + Along * (I * 330.f);
				Kit.Box(Base, FVector(560.f, 310.f, 260.f), FLinearColor(0.22f, 0.21f, 0.2f), Yaw);                     // коробка гаража
				Kit.Box(Base - Out * 285.f, FVector(8.f, 250.f, 215.f), Doors[(I + 4 + Side) % 4], Yaw);                 // ворота
				Kit.Box(Base + FVector(0, 0, 260.f), FVector(600.f, 330.f, 10.f), FLinearColor(0.1f, 0.1f, 0.11f), Yaw); // крыша
			}
			Kit.Lamp(Out * (Ring - 330.f) + Along * 500.f, kSodium, 420.f);
			Kit.Lamp(Out * (Ring - 330.f) - Along * 700.f, kSodium, 420.f);
		}
	}

	// ---------------- 1. Платформа электрички: раннее утро, туман ----------------
	Kit.Out = &SceneryPlatform;
	{
		Kit.Box(FVector(0, 0, -30.f), FVector(6000.f, 2200.f, 30.f), FLinearColor(0.42f, 0.42f, 0.4f));   // плита платформы
		for (int32 Side = -1; Side <= 1; Side += 2)
		{
			const float Y = Side * 1100.f;
			Kit.Box(FVector(0, Y, 0.f), FVector(6000.f, 40.f, 4.f), FLinearColor(0.85f, 0.75f, 0.1f));    // жёлтая линия у края
			for (int32 Rail = 0; Rail < 2; ++Rail)
			{
				Kit.Box(FVector(0, Y + Side * (220.f + Rail * 150.f), -130.f), FVector(9000.f, 8.f, 14.f), FLinearColor(0.3f, 0.28f, 0.26f)); // рельсы
			}
			for (int32 I = -14; I <= 14; ++I)
			{
				Kit.Box(FVector(I * 300.f, Y + Side * 295.f, -138.f), FVector(26.f, 260.f, 10.f), FLinearColor(0.16f, 0.12f, 0.09f));      // шпалы
			}
		}
		for (int32 I = -2; I <= 2; ++I)
		{
			Kit.Lamp(FVector(I * 1100.f, -1000.f, 0.f), FLinearColor(0.8f, 0.9f, 1.f), 260.f, 600.f);
		}
		// навес и табличка станции
		Kit.Box(FVector(0, -900.f, 330.f), FVector(1800.f, 320.f, 14.f), FLinearColor(0.2f, 0.24f, 0.3f));
		Kit.Box(FVector(-860.f, -900.f, 0.f), FVector(16.f, 16.f, 330.f), FLinearColor(0.15f, 0.15f, 0.17f));
		Kit.Box(FVector(860.f, -900.f, 0.f), FVector(16.f, 16.f, 330.f), FLinearColor(0.15f, 0.15f, 0.17f));
		Kit.Box(FVector(0, -1040.f, 250.f), FVector(520.f, 10.f, 70.f), FLinearColor(0.05f, 0.12f, 0.35f));
		for (int32 I = -1; I <= 1; I += 2)
		{
			Kit.Box(FVector(I * 480.f, -980.f, 0.f), FVector(220.f, 50.f, 45.f), FLinearColor(0.35f, 0.2f, 0.1f)); // лавки
		}
	}

	// ---------------- 2. Двор на Заречной: зимний вечер, свет из окон ----------------
	Kit.Out = &SceneryYard;
	{
		for (int32 Side = 0; Side < 4; ++Side)
		{
			const float Yaw = Side * 90.f;
			const FVector Out = FRotator(0.f, Yaw, 0.f).RotateVector(FVector(1, 0, 0));
			const FVector Along = FRotator(0.f, Yaw, 0.f).RotateVector(FVector(0, 1, 0));
			const FVector Base = Out * 2700.f;
			Kit.Box(Base, FVector(700.f, 3600.f, 1500.f), FLinearColor(0.34f, 0.35f, 0.38f), Yaw); // панельная пятиэтажка
			// окна: часть горит тёплым светом
			for (int32 Floor = 0; Floor < 5; ++Floor)
			{
				for (int32 Col = -6; Col <= 6; ++Col)
				{
					const bool bLit = ((Floor * 7 + Col * 3 + Side * 5) % 5) < 2;
					const FLinearColor Glass = bLit ? FLinearColor(1.f, 0.72f, 0.28f) : FLinearColor(0.05f, 0.07f, 0.12f);
					Kit.Box(Base - Out * 352.f + Along * (Col * 265.f) + FVector(0, 0, 120.f + Floor * 280.f), FVector(6.f, 130.f, 150.f), Glass, Yaw);
				}
			}
			Kit.Lamp(Out * 1150.f + Along * 520.f, kSodium, 520.f);
		}
		// сугробы и старая легковушка
		for (int32 I = 0; I < 10; ++I)
		{
			const float Angle = I * 36.f + 11.f;
			const FVector At = FRotator(0.f, Angle, 0.f).RotateVector(FVector(1500.f + (I % 3) * 140.f, 0, 0));
			Kit.Shape(Kit.Cylinder, At - FVector(0, 0, 30.f), FVector(360.f + (I % 4) * 60.f, 300.f, 70.f), FLinearColor(0.82f, 0.85f, 0.9f), Angle);
		}
		const FVector Car(-1250.f, 980.f, 0.f);
		Kit.Box(Car + FVector(0, 0, 25.f), FVector(410.f, 165.f, 55.f), FLinearColor(0.32f, 0.07f, 0.06f), 25.f);
		Kit.Box(Car + FVector(0, 0, 80.f), FVector(220.f, 150.f, 50.f), FLinearColor(0.18f, 0.2f, 0.24f), 25.f);
	}

	// вспышка в точке попадания
	if (APointLight* Flash = GetWorld()->SpawnActor<APointLight>(FVector(0, 0, 100), FRotator::ZeroRotator))
	{
		Flash->PointLightComponent->SetMobility(EComponentMobility::Movable);
		Flash->PointLightComponent->SetIntensityUnits(ELightUnits::Candelas);
		Flash->PointLightComponent->SetIntensity(0.f);
		Flash->PointLightComponent->SetAttenuationRadius(450.f);
		Flash->PointLightComponent->SetCastShadows(false);
		HitFlashLight = Flash;
	}
	// искра удара: светлый шарик, который за десятую секунды раздувается и гаснет
	{
		TArray<TObjectPtr<AActor>> Tmp;
		FStageKit SparkKit = Kit;
		SparkKit.Out = &Tmp;
		SparkActor = SparkKit.Shape(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")), FVector::ZeroVector, FVector(10.f, 10.f, 10.f), FLinearColor(4.f, 3.f, 1.5f));
		if (SparkActor) SparkActor->SetActorHiddenInGame(true);
	}
	FogActor = GetWorld()->SpawnActor<AExponentialHeightFog>(FVector(0, 0, 0), FRotator::ZeroRotator);
	if (FogActor) FogActor->GetComponent()->SetMobility(EComponentMobility::Movable);
}

// Настроение арены: время суток, цвет света, туман, цвет пола (раздел 9 ТЗ, столбец «Время и настроение»).
void AFightGameMode::ApplyMood()
{
	MoodApplied = ArenaKind;

	struct FMood { float SunPitch, SunYaw, SunLux; FLinearColor SunColor; float SkyIntensity; float Fog; FLinearColor FogColor; FLinearColor Floor; };
	static const FMood Moods[3] = {
		// гаражи: сумерки, тёплое низкое солнце, асфальт
		{ -11.f, 205.f, 4.0f, FLinearColor(1.f, 0.66f, 0.45f), 1.0f, 0.006f, FLinearColor(0.3f, 0.24f, 0.28f), FLinearColor(0.09f, 0.09f, 0.1f) },
		// платформа: раннее утро, холодный свет, густой туман, бетон
		{ -20.f, 235.f, 5.0f, FLinearColor(0.88f, 0.93f, 1.f), 2.0f, 0.02f, FLinearColor(0.55f, 0.62f, 0.7f), FLinearColor(0.17f, 0.17f, 0.17f) },
		// двор: зимний вечер, синие сумерки, снег
		{ -8.f, 250.f, 2.6f, FLinearColor(0.6f, 0.7f, 1.f), 1.0f, 0.008f, FLinearColor(0.16f, 0.2f, 0.32f), FLinearColor(0.42f, 0.46f, 0.54f) },
	};
	const FMood& Mood = Moods[FMath::Clamp(ArenaKind, 0, 2)];

	if (SunActor)
	{
		SunActor->SetActorRotation(FRotator(Mood.SunPitch, Mood.SunYaw, 0.f));
		ULightComponent* Sun = SunActor->GetLightComponent();
		Sun->SetIntensity(Mood.SunLux);
		Sun->SetLightColor(Mood.SunColor);
	}
	if (SkyActor)
	{
		USkyLightComponent* Sky = SkyActor->GetLightComponent();
		Sky->SetIntensity(Mood.SkyIntensity);
	}
	if (FogActor)
	{
		UExponentialHeightFogComponent* Fog = FogActor->GetComponent();
		Fog->SetFogDensity(Mood.Fog);
		Fog->SetFogInscatteringColor(Mood.FogColor);
		Fog->SetFogHeightFalloff(0.08f);
	}
	if (FloorMaterial) FloorMaterial->SetVectorParameterValue(TEXT("Color"), Mood.Floor);
}

// Эффекты кадра: вспышка в точке удара, затухание вспышки экрана, уровень VHS-фильтра.
// Время здесь настоящее (DeltaSeconds): это картинка, к симуляции отношения не имеет.
void AFightGameMode::TickEffects(float DeltaSeconds)
{
	if (MoodApplied != ArenaKind) ApplyMood();

	for (AActor* Actor : SceneryGarages) { if (Actor) Actor->SetActorHiddenInGame(ArenaKind != 0); }
	for (AActor* Actor : SceneryPlatform) { if (Actor) Actor->SetActorHiddenInGame(ArenaKind != 1); }
	for (AActor* Actor : SceneryYard) { if (Actor) Actor->SetActorHiddenInGame(ArenaKind != 2); }

	if (HitFlashLight)
	{
		HitFlashSeconds = FMath::Max(0.f, HitFlashSeconds - DeltaSeconds);
		const float Alpha = FMath::Clamp(HitFlashSeconds / 0.12f, 0.f, 1.f);
		HitFlashLight->SetActorLocation(SparkLocation + FVector(0, 0, 10.f));
		HitFlashLight->PointLightComponent->SetLightColor(HitFlashColor);
		HitFlashLight->PointLightComponent->SetIntensity(HitFlashPower * Alpha * Alpha);
	}

	if (SparkActor)
	{
		const float T = 1.f - FMath::Clamp(HitFlashSeconds / 0.12f, 0.f, 1.f); // 0 — только что ударили, 1 — погасла
		SparkActor->SetActorHiddenInGame(HitFlashSeconds <= 0.f);
		SparkActor->SetActorLocation(SparkLocation);
		SparkActor->SetActorScale3D(FVector(0.08f + 0.28f * T));
	}

	ScreenFlashAlpha = FMath::FInterpTo(ScreenFlashAlpha, 0.f, DeltaSeconds, 9.f);

	// В бою — выбранный уровень фильтра; в меню, на паузе и в итогах — полный (если фильтр не выключен).
	if (FightCamera)
	{
		const int32 Level = (VhsSetting == 0) ? 0 : (Screen == EScreen::Fight ? VhsSetting : 2);
		FightCamera->SetVhsLevel(Level);
	}
}

// Удар случился: искра-вспышка, тряска камеры и вспышка экрана — по таблице «Ощущение удара» раздела 5.
void AFightGameMode::PlayHitFeedback(int32 Result, bool bHeavy)
{
	const bool bBlock = (Result == Fc::Hr_Block);
	const bool bCounter = (Result == Fc::Hr_Counter);
	const bool bWall = (Result == Fc::Hr_WallSplat || Result == Fc::Hr_CrowdBounce || Result == Fc::Hr_ArenaBreak);

	HitFlashSeconds = 0.12f;
	HitFlashColor = bBlock ? FLinearColor(0.55f, 0.75f, 1.f) : (bCounter ? FLinearColor(1.f, 0.15f, 0.1f) : FLinearColor(1.f, 0.8f, 0.45f));
	HitFlashPower = bBlock ? 60.f : (bHeavy || bCounter || bWall ? 380.f : 170.f);

	if (FightCamera && !bBlock)
	{
		if (bWall) FightCamera->AddShake(9.f);          // вмазка / разрушение: 12 кадров хитстопа
		else if (bHeavy) FightCamera->AddShake(5.f);    // тяжёлый удар: лёгкая тряска
		else if (bCounter) FightCamera->AddShake(3.f);
	}

	if (bCounter) { ScreenFlashColor = FLinearColor(1.f, 0.05f, 0.03f); ScreenFlashAlpha = 0.28f; } // красная вспышка
	else if (Result == Fc::Hr_ArenaBreak) { ScreenFlashColor = FLinearColor::White; ScreenFlashAlpha = 0.6f; }
	else if (bWall) { ScreenFlashColor = FLinearColor::White; ScreenFlashAlpha = 0.2f; }

	// звук удара — по тому же событию симуляции, что и искра
	if (bWall) PlayFx(TEXT("wall"));
	else if (bCounter) PlayFx(TEXT("hit_counter"));
	else if (Result == Fc::Hr_Hit) PlayFx(bHeavy ? TEXT("hit_heavy") : (State.EventDamage >= 12 ? TEXT("hit_mid") : TEXT("hit_light")));
	else if (bBlock || Result == Fc::Hr_Armor) PlayFx(TEXT("block"));
	else if (Result == Fc::Hr_Parry || Result == Fc::Hr_ThrowBreak) PlayFx(TEXT("block"), 1.f, 1.35f);
	else if (Result == Fc::Hr_Throw) PlayFx(TEXT("throw"));
}

void AFightGameMode::PlayFx(FName Name, float Volume, float Pitch)
{
	TObjectPtr<USoundBase>* Known = FxSounds.Find(Name);
	if (!Known)
	{
		const FString Asset = Name.ToString();
		const FString Package = TEXT("/Game/Sounds/") + Asset;
		USoundBase* Loaded = FPackageName::DoesPackageExist(Package) ? LoadObject<USoundBase>(nullptr, *(Package + TEXT(".") + Asset)) : nullptr;
		UE_LOG(LogTemp, Display, TEXT("Звук '%s': %s"), *Asset, Loaded ? TEXT("загружен") : TEXT("не найден"));
		Known = &FxSounds.Add(Name, Loaded);
	}
	if (Known->Get()) UGameplayStatics::PlaySound2D(this, Known->Get(), Volume, Pitch * FMath::FRandRange(0.94f, 1.06f));
}
