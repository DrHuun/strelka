#include "FighterActor.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	const float kFrame = 1.f / 60.f; // один кадр симуляции в секундах клипа

	// Манекены и клипы из шаблонов движка. В открытый репозиторий они не входят (контент Epic);
	// без них игра работает на заглушках.
	const TCHAR* kMeshPaths[2] = {
		TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"),
		TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple") };

	const TCHAR* kClipPaths[] = {
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Walk/MF_Unarmed_Walk_Fwd"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Walk/MF_Unarmed_Walk_Bwd"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Walk/MF_Unarmed_Walk_Left"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Walk/MF_Unarmed_Walk_Right"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Bwd"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_Attack_01"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_Attack_02"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_Attack_03"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_ChargedAttack"),
		TEXT("/Game/Characters/Mannequins/Anims/Rifle/HitReact/MM_HitReact_Front_Lgt_01"),
		TEXT("/Game/Characters/Mannequins/Anims/Rifle/HitReact/MM_HitReact_Front_Med_01"),
		TEXT("/Game/Characters/Mannequins/Anims/Rifle/HitReact/MM_HitReact_Front_Hvy_01"),
		TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Back_01"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jump/MM_Fall_Loop"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jump/MM_Land"),
	};

	template <typename T>
	T* LoadIfExists(const FString& PackagePath)
	{
		// сначала проверяем, что пакет есть на диске: иначе LoadObject засыпал бы лог ошибками
		const FString Package = FPackageName::ObjectPathToPackageName(PackagePath);
		if (!FPackageName::DoesPackageExist(Package)) return nullptr;
		const FString Object = PackagePath.Contains(TEXT(".")) ? PackagePath : (PackagePath + TEXT(".") + FPackageName::GetShortName(Package));
		return LoadObject<T>(nullptr, *Object);
	}
}

AFighterActor::AFighterActor()
{
	PrimaryActorTick.bCanEverTick = false;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	auto MakePart = [this](const TCHAR* Name, UStaticMesh* Mesh)
	{
		UStaticMeshComponent* Part = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		Part->SetupAttachment(Root);
		Part->SetStaticMesh(Mesh);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision); // физика движка в бою не участвует
		Part->SetGenerateOverlapEvents(false);
		return Part;
	};
	Body = MakePart(TEXT("Body"), Cylinder.Object);
	Head = MakePart(TEXT("Head"), Sphere.Object);
	Nose = MakePart(TEXT("Nose"), Cube.Object);

	Mannequin = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Mannequin"));
	Mannequin->SetupAttachment(Root);
	Mannequin->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mannequin->SetGenerateOverlapEvents(false);
	Mannequin->SetRelativeRotation(FRotator(0.f, -90.f, 0.f)); // манекен Unreal смотрит вдоль +Y
	Mannequin->SetVisibility(false);
}

void AFighterActor::SetupVisual(int32 PlayerIndex, const FLinearColor& InColor)
{
	BaseColor = InColor;

	// --- заглушка ---
	if (!Material)
	{
		if (UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
		{
			Material = UMaterialInstanceDynamic::Create(Parent, this);
			Body->SetMaterial(0, Material);
			Head->SetMaterial(0, Material);
			Nose->SetMaterial(0, Material);
		}
	}
	if (Material) Material->SetVectorParameterValue(TEXT("Color"), BaseColor);

	// --- манекен, если его ассеты есть в проекте ---
	USkeletalMesh* Mesh = LoadIfExists<USkeletalMesh>(kMeshPaths[FMath::Clamp(PlayerIndex, 0, 1)]);
	int32 Loaded = 0;
	if (Mesh)
	{
		static_assert(UE_ARRAY_COUNT(kClipPaths) == C_Num, "clip list must match EClip");
		for (int32 I = 0; I < C_Num; ++I)
		{
			Clips[I] = LoadIfExists<UAnimSequence>(kClipPaths[I]);
			if (!Clips[I]) continue;
			++Loaded;
			// Clips must not move the figure: the simulation moves fighters (root motion is baked into move data).
			// The flag is set on the loaded object in memory only; the asset on disk is untouched.
			Clips[I]->bForceRootLock = true;
		}
	}

	bMannequin = (Mesh != nullptr && Clips[C_Idle] != nullptr);
	if (bMannequin)
	{
		Mannequin->SetSkeletalMesh(Mesh);
		// Анимацией управляем сами: один клип, время ставится вручную, сам он не проигрывается.
		Mannequin->SetAnimationMode(EAnimationMode::AnimationSingleNode);
		Mannequin->SetVisibility(true);
		// цвет игрока — в краске манекена (параметр «Paint Tint» его материала)
		for (int32 Slot = 0; Slot < Mannequin->GetNumMaterials(); ++Slot)
		{
			if (UMaterialInstanceDynamic* Paint = Mannequin->CreateDynamicMaterialInstance(Slot))
			{
				Paint->SetVectorParameterValue(TEXT("Paint Tint"), BaseColor);
			}
		}
		Body->SetVisibility(false);
		Head->SetVisibility(false);
		Nose->SetVisibility(false);
		CurrentClip = nullptr;
	}
	UE_LOG(LogTemp, Display, TEXT("Боец %d: %s (клипов %d из %d)"), PlayerIndex + 1, bMannequin ? TEXT("манекен") : TEXT("заглушка"), Loaded, (int32)C_Num);
}

void AFighterActor::Pose(EClip Clip, float Seconds, bool bLoop)
{
	UAnimSequence* Anim = Clips[Clip] ? Clips[Clip].Get() : Clips[C_Idle].Get();
	if (!Anim) return;
	if (CurrentClip != Anim)
	{
		CurrentClip = Anim;
		Mannequin->SetAnimation(Anim);
		Mannequin->SetPlayRate(0.f);
	}
	const float Length = Anim->GetPlayLength();
	float Time = Seconds;
	if (bLoop && Length > KINDA_SMALL_NUMBER) Time = FMath::Fmod(Seconds, Length);
	Mannequin->SetPosition(FMath::Clamp(Time, 0.f, FMath::Max(Length - 0.001f, 0.f)), false);
}

void AFighterActor::UpdateFromState(const Fc::Fighter& F, int32 MatchFrame, const Fc::MoveDef* Move)
{
	// Поворот считается из единичного вектора симуляции; float здесь можно — это только картинка.
	const float Yaw = FMath::RadiansToDegrees(FMath::Atan2((float)F.FaceY, (float)F.FaceX));
	SetActorLocationAndRotation(ToWorld(F.X, F.Y, F.Z), FRotator(0.f, Yaw, 0.f));

	if (bMannequin) UpdateMannequin(F, MatchFrame, Move);
	else UpdatePlaceholder(F);
}

// Поза по номеру кадра: клип выбирается по состоянию, время в клипе — по кадрам симуляции.
// Так картинка всегда совпадает с хитбоксами и переживает откат: одинаковое состояние — одинаковая поза.
void AFighterActor::UpdateMannequin(const Fc::Fighter& F, int32 MatchFrame, const Fc::MoveDef* Move)
{
	const float Loop = MatchFrame * kFrame;
	const bool bFwd = (F.PrevIn & Fc::In_Fwd) != 0, bBack = (F.PrevIn & Fc::In_Back) != 0;
	float ScaleZ = 1.f;
	float Lie = 0.f; // 0 - upright, 1 - lying on the floor along the facing direction (like the hurtbox)

	switch (F.State)
	{
	case Fc::St_Idle:
		if (bFwd) Pose(C_WalkFwd, Loop, true);
		else if (bBack) Pose(C_WalkBack, Loop, true);
		else Pose(C_Idle, Loop, true);
		break;

	case Fc::St_Crouch:
		Pose(C_Idle, Loop, true);
		ScaleZ = 0.62f; // клипа приседа в комплекте нет — временно сжимаем манекен
		break;

	case Fc::St_Dash:
	case Fc::St_Run:
		Pose(C_JogFwd, Loop, true);
		break;

	case Fc::St_Backdash:
		Pose(C_JogBack, Loop, true);
		break;

	case Fc::St_Sidestep:
	case Fc::St_Sidewalk:
		Pose(F.SideSign > 0 ? C_WalkRight : C_WalkLeft, Loop * 1.5f, true);
		break;

	case Fc::St_Roll:
		Pose(C_Idle, 0.f, false);
		Lie = 1.f;
		break;

	case Fc::St_Attack:
		if (Move)
		{
			// Клип растягивается на весь приём: кадр N приёма — доля N / Total клипа.
			const int32 Total = FMath::Max(Fc::MoveTotalFrames(*Move), 1);
			const EClip Clip = (Move->Hitstop >= Fc::kHeavyHitstop) ? C_AttackHeavy
				: (Move->Level == Fc::Lv_Throw ? C_Attack3 : ((Move->Buttons & (Fc::In_3 | Fc::In_4)) ? C_Attack2 : C_Attack1));
			UAnimSequence* Anim = Clips[Clip] ? Clips[Clip].Get() : Clips[C_Idle].Get();
			Pose(Clip, Anim ? Anim->GetPlayLength() * (float)F.MoveFrame / (float)Total : 0.f, false);
			if (Move->LowStance) ScaleZ = 0.62f;
		}
		break;

	case Fc::St_ThrowHold:
		Pose(C_Attack3, F.StateFrame * kFrame, false);
		break;

	case Fc::St_HitStun:
	case Fc::St_Thrown:
		Pose(C_HitLight, 0.12f, false);
		break;

	case Fc::St_BlockStun:
		Pose(C_HitLight, 0.04f, false);
		if (F.Crouching) ScaleZ = 0.62f;
		break;

	case Fc::St_Spin:
	case Fc::St_WallSplat:
	case Fc::St_CrowdBounce:
		Pose(C_HitHeavy, 0.2f, false);
		break;

	case Fc::St_Recover:
		Pose(C_HitMedium, 0.1f, false);
		break;

	case Fc::St_Air:
		Pose(C_Fall, Loop, true);
		break;

	case Fc::St_Down:
	case Fc::St_KO:
		Pose(C_Idle, 0.f, false);
		Lie = 1.f;
		break;

	case Fc::St_GetUp:
		// rises from the floor over the get-up time
		Pose(C_Idle, 0.f, false);
		Lie = 1.f - FMath::Clamp((float)F.StateFrame / (float)Fc::kGetUpFrames, 0.f, 1.f);
		break;

	default:
		Pose(C_Idle, Loop, true);
		break;
	}

	Mannequin->SetRelativeScale3D(FVector(1.f, 1.f, ScaleZ));

	// There is no lying clip in the engine set, so the figure is laid down by rotation.
	const FQuat Upright = FRotator(0.f, -90.f, 0.f).Quaternion();
	const FQuat Lying = FQuat(FVector::YAxisVector, -HALF_PI) * Upright;
	Mannequin->SetRelativeLocationAndRotation(FMath::Lerp(FVector::ZeroVector, FVector(90.f, 0.f, 22.f), Lie), FQuat::Slerp(Upright, Lying, Lie));
}

void AFighterActor::UpdatePlaceholder(const Fc::Fighter& F)
{
	const bool bLying = (F.State == Fc::St_Air || F.State == Fc::St_Down || F.State == Fc::St_KO || F.State == Fc::St_Roll);
	const bool bLow = F.Crouching || F.State == Fc::St_GetUp;
	if (bLying)
	{
		// горизонтально вдоль «вперёд», как хёртбокс в симуляции
		Body->SetRelativeLocationAndRotation(FVector(0, 0, 25), FRotator(90, 0, 0));
		Body->SetRelativeScale3D(FVector(0.5, 0.5, 1.2));
		Head->SetRelativeLocation(FVector(-75, 0, 25));
		Nose->SetRelativeLocation(FVector(-75, 0, 45));
	}
	else
	{
		const float Height = bLow ? 85.f : 150.f;
		const float Radius = bLow ? 30.f : 28.f;
		Body->SetRelativeLocationAndRotation(FVector(0, 0, Height * 0.5f), FRotator::ZeroRotator);
		Body->SetRelativeScale3D(FVector(Radius * 0.02f, Radius * 0.02f, Height * 0.01f));
		Head->SetRelativeLocation(FVector(0, 0, Height + 14.f));
		Nose->SetRelativeLocation(FVector(17, 0, Height + 14.f));
	}
	Head->SetRelativeScale3D(FVector(0.3));
	Nose->SetRelativeScale3D(FVector(0.12, 0.06, 0.06));

	if (Material)
	{
		FLinearColor Color = BaseColor;
		switch (F.State)
		{
		case Fc::St_HitStun:
		case Fc::St_Air:
		case Fc::St_Spin:
		case Fc::St_WallSplat:
		case Fc::St_Thrown:    Color = FMath::Lerp(BaseColor, FLinearColor::White, 0.6f); break;
		case Fc::St_BlockStun: Color = FMath::Lerp(BaseColor, FLinearColor(0.1f, 0.1f, 0.1f), 0.5f); break;
		case Fc::St_Down:
		case Fc::St_KO:        Color = FMath::Lerp(BaseColor, FLinearColor::Black, 0.6f); break;
		default: break;
		}
		Material->SetVectorParameterValue(TEXT("Color"), Color);
	}
}
