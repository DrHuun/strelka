#include "FighterActor.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	const float kFrame = 1.f / 60.f; // один кадр симуляции в секундах клипа

	// ---------- манекены Unreal (контент Epic, в репозиторий не входят) ----------
	const TCHAR* kEpicMeshPaths[2] = {
		TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"),
		TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple") };

	// порядок — как в EClip; пустая строка — такого клипа в наборе нет
	const TCHAR* kEpicClips[] = {
		TEXT("Unarmed/MM_Idle"), TEXT("Unarmed/Walk/MF_Unarmed_Walk_Fwd"), TEXT("Unarmed/Walk/MF_Unarmed_Walk_Bwd"),
		TEXT("Unarmed/Walk/MF_Unarmed_Walk_Left"), TEXT("Unarmed/Walk/MF_Unarmed_Walk_Right"),
		TEXT("Unarmed/Jog/MF_Unarmed_Jog_Fwd"), TEXT("Unarmed/Jog/MF_Unarmed_Jog_Bwd"),
		TEXT("Unarmed/Attack/MM_Attack_01"), TEXT("Unarmed/Attack/MM_Attack_02"), TEXT("Unarmed/Attack/MM_Attack_03"), TEXT("Unarmed/Attack/MM_ChargedAttack"),
		TEXT("Rifle/HitReact/MM_HitReact_Front_Lgt_01"), TEXT("Rifle/HitReact/MM_HitReact_Front_Med_01"), TEXT("Rifle/HitReact/MM_HitReact_Front_Hvy_01"),
		TEXT("Death/MM_Death_Back_01"), TEXT("Unarmed/Jump/MM_Fall_Loop"), TEXT("Unarmed/Jump/MM_Land"),
		TEXT(""), TEXT(""), TEXT(""), TEXT(""), TEXT("") };

	// ---------- модели Quaternius (CC0): клипы Universal Animation Library ----------
	const TCHAR* kQuaterniusClips[] = {
		TEXT("Idle_Loop"), TEXT("Walk_Loop"), TEXT("Walk_Loop"), TEXT("Walk_Loop"), TEXT("Walk_Loop"),
		TEXT("Sprint_Loop"), TEXT("Jog_Fwd_Loop"),
		TEXT("Punch_Jab"), TEXT("Punch_Cross"), TEXT("OverhandThrow"), TEXT("Sword_Attack"),
		TEXT("Hit_Chest"), TEXT("Hit_Head"), TEXT("Hit_Knockback"),
		TEXT("Death01"), TEXT("Jump_Loop"), TEXT("Jump_Land"),
		TEXT("Crouch_Idle_Loop"), TEXT("Sword_Block"), TEXT("LayToIdle"), TEXT("Roll"), TEXT("Melee_Hook") };

	template <typename T>
	T* LoadIfExists(const FString& PackagePath)
	{
		// сначала проверяем, что пакет есть на диске: иначе LoadObject засыпал бы лог ошибками
		if (!FPackageName::DoesPackageExist(PackagePath)) return nullptr;
		return LoadObject<T>(nullptr, *(PackagePath + TEXT(".") + FPackageName::GetShortName(PackagePath)));
	}

	// ---------- костюмы ----------
	struct FPalette { const TCHAR* Name; FLinearColor Primary; FLinearColor Secondary; };
	const FPalette kPalettes[AFighterActor::kNumColors] = {
		{ TEXT("синий с белым"),    FLinearColor(0.03f, 0.16f, 0.75f), FLinearColor(0.85f, 0.85f, 0.85f) },
		{ TEXT("красный с чёрным"), FLinearColor(0.75f, 0.05f, 0.04f), FLinearColor(0.03f, 0.03f, 0.03f) },
		{ TEXT("зелёный с белым"),  FLinearColor(0.03f, 0.35f, 0.12f), FLinearColor(0.85f, 0.85f, 0.85f) },
		{ TEXT("чёрный с золотом"), FLinearColor(0.03f, 0.03f, 0.035f), FLinearColor(0.85f, 0.62f, 0.08f) },
	};

	enum EShape { Sh_Cube, Sh_Cylinder, Sh_Sphere };
	enum EPaint { Pt_Primary, Pt_Secondary, Pt_Dark, Pt_Light, Pt_Leather, Pt_Denim };

	struct FPiece { const TCHAR* Bone; EShape Shape; FVector Offset; FVector SizeCm; EPaint Paint; };
	// Mask — вариант выкройки (0 — длинный рукав, 1 — короткий рукав, 2 — высокий ворот); дальше — чем окрашены
	// куртка, штаны и обувь. Аксессуары из примитивов на костях — кепка, косынка.
	struct FOutfit { const TCHAR* Name; int32 Mask; EPaint Jacket; EPaint Trousers; EPaint Shoes; TArray<FPiece> Pieces; };

	const TArray<FOutfit>& OutfitsFor(const FString& FighterId)
	{
		static const TArray<FOutfit> Sanya = {
			{ TEXT("спортивный костюм"), 0, Pt_Primary, Pt_Primary, Pt_Light, {
				{ TEXT("head"), Sh_Cylinder, FVector(0, 0, 11.5f), FVector(21, 21, 7), Pt_Primary },     // кепка
				{ TEXT("head"), Sh_Cube,     FVector(13, 0, 9), FVector(11, 16, 1.5f), Pt_Primary } } }, // козырёк
			{ TEXT("кожанка и джинсы"), 0, Pt_Leather, Pt_Denim, Pt_Dark, {} },
			{ TEXT("футболка и треники"), 1, Pt_Secondary, Pt_Primary, Pt_Light, {} },
		};
		static const TArray<FOutfit> Tamara = {
			{ TEXT("рыночная: светлая кофта"), 0, Pt_Light, Pt_Primary, Pt_Dark, {
				{ TEXT("head"), Sh_Sphere, FVector(-2, 0, 8), FVector(23, 24, 13), Pt_Primary } } },     // косынка
			{ TEXT("самбовка"), 1, Pt_Primary, Pt_Secondary, Pt_Light, {} },
			{ TEXT("зимняя: свитер под горло"), 2, Pt_Primary, Pt_Denim, Pt_Dark, {} },
		};
		return FighterId == TEXT("TAM") ? Tamara : Sanya;
	}

	FLinearColor PaintOf(const FPalette& Palette, EPaint Paint)
	{
		switch (Paint)
		{
		case Pt_Secondary: return Palette.Secondary;
		case Pt_Dark:      return FLinearColor(0.03f, 0.03f, 0.035f);
		case Pt_Light:     return FLinearColor(0.85f, 0.83f, 0.78f);
		case Pt_Leather:   return FLinearColor(0.07f, 0.04f, 0.025f);
		case Pt_Denim:     return FLinearColor(0.08f, 0.14f, 0.3f);
		default:           return Palette.Primary;
		}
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
	Mannequin->SetRelativeRotation(FRotator(0.f, -90.f, 0.f)); // и манекен Unreal, и модели из glTF смотрят вдоль +Y
	Mannequin->SetVisibility(false);
}

void AFighterActor::SetupVisual(int32 PlayerIndex, const FLinearColor& InColor)
{
	Player = FMath::Clamp(PlayerIndex, 0, 1);
	BaseColor = InColor;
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
}

// ---------------------------------------------------------------- загрузка тела

bool AFighterActor::LoadQuaternius(const FString& Model)
{
	const FString Dir = FString::Printf(TEXT("/Game/Fighters/%s/%s/SkeletalMeshes/"), *Model, *Model);
	// имя основного меша в исходных файлах разное: SuperHero_Male / Superhero_Female
	USkeletalMesh* Mesh = LoadIfExists<USkeletalMesh>(Dir + TEXT("SuperHero_") + Model);
	if (!Mesh) Mesh = LoadIfExists<USkeletalMesh>(Dir + TEXT("Superhero_") + Model);
	if (!Mesh) return false;

	static_assert(UE_ARRAY_COUNT(kQuaterniusClips) == C_Num, "clip list must match EClip");
	for (int32 I = 0; I < C_Num; ++I)
	{
		Clips[I] = LoadIfExists<UAnimSequence>(Dir + Model + kQuaterniusClips[I]);
		if (Clips[I]) Clips[I]->bForceRootLock = true; // бойца двигает только симуляция
	}
	if (!Clips[C_Idle]) return false;

	Mannequin->SetSkeletalMesh(Mesh);
	Mannequin->SetAnimationMode(EAnimationMode::AnimationSingleNode);

	NamedClips.Reset();
	// брови, глаза и причёска — отдельные меши на том же скелете: ведём их за телом
	for (USkeletalMeshComponent* Old : FollowerMeshes) { if (Old) Old->DestroyComponent(); }
	FollowerMeshes.Reset();
	for (const TCHAR* Extra : { TEXT("Eyebrows"), TEXT("Eyes"), TEXT("Hair") })
	{
		USkeletalMesh* ExtraMesh = LoadIfExists<USkeletalMesh>(Dir + Extra);
		if (!ExtraMesh) continue;
		USkeletalMeshComponent* Part = NewObject<USkeletalMeshComponent>(this);
		Part->SetSkeletalMesh(ExtraMesh);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetupAttachment(Mannequin);
		Part->RegisterComponent();
		Part->SetLeaderPoseComponent(Mannequin);
		FollowerMeshes.Add(Part);
		// волосы и брови в наборе серые — под окраску: множитель цвета материала glTF
		if (FCString::Strcmp(Extra, TEXT("Eyes")) != 0)
		{
			const FLinearColor HairColor = (Model == TEXT("Female")) ? FLinearColor(0.16f, 0.07f, 0.03f) : FLinearColor(0.3f, 0.22f, 0.12f);
			for (int32 Slot = 0; Slot < Part->GetNumMaterials(); ++Slot)
			{
				if (UMaterialInstanceDynamic* Dye = Part->CreateDynamicMaterialInstance(Slot)) Dye->SetVectorParameterValue(TEXT("BaseColorFactor"), HairColor);
			}
		}
	}

	// материал одежды: кожа + маска куртки, штанов и обуви, цвета задаёт костюм
	ClothMaterial = nullptr;
	if (UMaterialInterface* Cloth = LoadIfExists<UMaterialInterface>(FString::Printf(TEXT("/Game/Fighters/MI_%s_Cloth"), *Model)))
	{
		ClothMaterial = UMaterialInstanceDynamic::Create(Cloth, this);
		Mannequin->SetMaterial(0, ClothMaterial);
	}
	PaintMaterials.Reset();
	return true;
}

bool AFighterActor::LoadEpicMannequin()
{
	USkeletalMesh* Mesh = LoadIfExists<USkeletalMesh>(kEpicMeshPaths[Player]);
	if (!Mesh) return false;
	static_assert(UE_ARRAY_COUNT(kEpicClips) == C_Num, "clip list must match EClip");
	for (int32 I = 0; I < C_Num; ++I)
	{
		Clips[I] = FCString::Strlen(kEpicClips[I]) > 0 ? LoadIfExists<UAnimSequence>(FString(TEXT("/Game/Characters/Mannequins/Anims/")) + kEpicClips[I]) : nullptr;
		if (Clips[I]) Clips[I]->bForceRootLock = true;
	}
	if (!Clips[C_Idle]) return false;

	Mannequin->SetSkeletalMesh(Mesh);
	Mannequin->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	for (USkeletalMeshComponent* Old : FollowerMeshes) { if (Old) Old->DestroyComponent(); }
	FollowerMeshes.Reset();
	NamedClips.Reset();
	ClothMaterial = nullptr;
	// краска манекена — параметр «Paint Tint» его материала
	PaintMaterials.Reset();
	for (int32 Slot = 0; Slot < Mannequin->GetNumMaterials(); ++Slot) PaintMaterials.Add(Mannequin->CreateDynamicMaterialInstance(Slot));
	return true;
}

// ---------------------------------------------------------------- костюм

const TCHAR* AFighterActor::OutfitName(const FString& FighterId, int32 Outfit)
{
	const TArray<FOutfit>& List = OutfitsFor(FighterId);
	return List[FMath::Clamp(Outfit, 0, List.Num() - 1)].Name;
}

const TCHAR* AFighterActor::ColorName(int32 ColorIndex)
{
	return kPalettes[FMath::Clamp(ColorIndex, 0, kNumColors - 1)].Name;
}

void AFighterActor::SetCostume(const FString& FighterId, const FString& Model, int32 Outfit, int32 ColorIndex)
{
	// тело: лучшая из доступных картинок
	if (LoadedModel != Model || Body3D == EBody::Placeholder)
	{
		LoadedModel = Model;
		CurrentClip = nullptr;
		Body3D = LoadQuaternius(Model) ? EBody::Quaternius : (LoadEpicMannequin() ? EBody::EpicMannequin : EBody::Placeholder);
		const bool b3D = (Body3D != EBody::Placeholder);
		Mannequin->SetVisibility(b3D, true);
		Body->SetVisibility(!b3D);
		Head->SetVisibility(!b3D);
		Nose->SetVisibility(!b3D);
		UE_LOG(LogTemp, Display, TEXT("Боец %d (%s): %s"), Player + 1, *FighterId,
			Body3D == EBody::Quaternius ? TEXT("модель Quaternius") : (Body3D == EBody::EpicMannequin ? TEXT("манекен Unreal") : TEXT("заглушка")));
	}

	const FPalette& Palette = kPalettes[FMath::Clamp(ColorIndex, 0, kNumColors - 1)];
	const TArray<FOutfit>& Outfits = OutfitsFor(FighterId);
	const FOutfit& Chosen = Outfits[FMath::Clamp(Outfit, 0, Outfits.Num() - 1)];

	BaseColor = Palette.Primary;
	if (Material) Material->SetVectorParameterValue(TEXT("Color"), BaseColor); // заглушка красится основным цветом

	if (Body3D == EBody::Quaternius && ClothMaterial)
	{
		ClothMaterial->SetVectorParameterValue(TEXT("Jacket"), PaintOf(Palette, Chosen.Jacket));
		ClothMaterial->SetVectorParameterValue(TEXT("Trousers"), PaintOf(Palette, Chosen.Trousers));
		ClothMaterial->SetVectorParameterValue(TEXT("Shoes"), PaintOf(Palette, Chosen.Shoes));
		if (UTexture2D* Mask = LoadIfExists<UTexture2D>(FString::Printf(TEXT("/Game/Fighters/T_%s_Mask%d"), *Model, Chosen.Mask)))
		{
			ClothMaterial->SetTextureParameterValue(TEXT("Mask"), Mask);
		}
	}
	// у манекена Unreal одежды нет — только краска: конечности одним цветом, корпус другим
	PaintColors[0] = PaintOf(Palette, Chosen.Trousers);
	PaintColors[1] = PaintOf(Palette, Chosen.Jacket);
	ApplyPaint(false);

	for (UStaticMeshComponent* Old : AccessoryMeshes) { if (Old) Old->DestroyComponent(); }
	AccessoryMeshes.Reset();
	Accessories.Reset();
	// Primitive accessories were fitted to the Epic mannequin's head; on the Quaternius people they sit wrong,
	// and those models have real painted clothing, so accessories are only used for the mannequin fallback.
	if (Body3D != EBody::EpicMannequin) return;

	static const TCHAR* ShapePaths[3] = { TEXT("/Engine/BasicShapes/Cube.Cube"), TEXT("/Engine/BasicShapes/Cylinder.Cylinder"), TEXT("/Engine/BasicShapes/Sphere.Sphere") };
	UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	for (const FPiece& Piece : Chosen.Pieces)
	{
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(this);
		Part->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, ShapePaths[Piece.Shape]));
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetupAttachment(Root);
		Part->RegisterComponent();
		Part->SetWorldScale3D(Piece.SizeCm / 100.f);
		if (Parent)
		{
			UMaterialInstanceDynamic* Paint = UMaterialInstanceDynamic::Create(Parent, this);
			Paint->SetVectorParameterValue(TEXT("Color"), PaintOf(Palette, Piece.Paint));
			Part->SetMaterial(0, Paint);
		}
		AccessoryMeshes.Add(Part);
		FAccessory& Slot = Accessories.AddDefaulted_GetRef();
		Slot.Bone = FName(Piece.Bone);
		Slot.Offset = Piece.Offset;
	}
}

void AFighterActor::ApplyPaint(bool bHitFlash)
{
	bFlashApplied = bHitFlash;
	for (int32 Slot = 0; Slot < PaintMaterials.Num(); ++Slot)
	{
		if (!PaintMaterials[Slot]) continue;
		const FLinearColor Color = PaintColors[FMath::Min(Slot, 1)];
		PaintMaterials[Slot]->SetVectorParameterValue(TEXT("Paint Tint"), bHitFlash ? FMath::Lerp(Color, FLinearColor::White, 0.75f) : Color);
	}
}

// Одежда следует за костями: положение — от кости, ориентация — от корпуса бойца (включая лежание).
void AFighterActor::UpdateAccessories()
{
	if (Accessories.Num() == 0) return;
	Mannequin->RefreshBoneTransforms(); // поза только что выставлена — кости нужны уже в этом кадре
	const FQuat Basis = Mannequin->GetComponentQuat() * FRotator(0.f, 90.f, 0.f).Quaternion();
	const FVector Squash = Mannequin->GetRelativeScale3D();
	for (int32 I = 0; I < Accessories.Num(); ++I)
	{
		if (!AccessoryMeshes[I]) continue;
		const FVector Bone = Mannequin->GetSocketLocation(Accessories[I].Bone);
		AccessoryMeshes[I]->SetWorldLocationAndRotation(Bone + Basis.RotateVector(Accessories[I].Offset * Squash), Basis);
	}
}

// ---------------------------------------------------------------- поза

float AFighterActor::ClipLength(EClip Clip) const
{
	const UAnimSequence* Anim = Clips[Clip] ? Clips[Clip].Get() : Clips[C_Idle].Get();
	return Anim ? Anim->GetPlayLength() : 1.f;
}

UAnimSequence* AFighterActor::NamedClip(const FString& Name)
{
	if (Name.IsEmpty() || Body3D != EBody::Quaternius) return nullptr;
	if (const TObjectPtr<UAnimSequence>* Known = NamedClips.Find(Name)) return Known->Get();
	UAnimSequence* Anim = LoadIfExists<UAnimSequence>(FString::Printf(TEXT("/Game/Fighters/%s/%s/SkeletalMeshes/%s%s"), *LoadedModel, *LoadedModel, *LoadedModel, *Name));
	if (Anim) Anim->bForceRootLock = true;
	else UE_LOG(LogTemp, Warning, TEXT("Клипа '%s' у модели %s нет — приём покажется клипом по умолчанию"), *Name, *LoadedModel);
	NamedClips.Add(Name, Anim); // отсутствие тоже запоминаем, чтобы не искать каждый кадр
	return Anim;
}

void AFighterActor::Pose(EClip Clip, float Seconds, bool bLoop, bool bReverse)
{
	PoseAnim(Clips[Clip] ? Clips[Clip].Get() : Clips[C_Idle].Get(), Seconds, bLoop, bReverse);
}

bool AFighterActor::PoseNamed(const TCHAR* Name, float Seconds, bool bLoop, bool bReverse)
{
	UAnimSequence* Anim = NamedClip(Name);
	if (!Anim) return false;
	PoseAnim(Anim, Seconds, bLoop, bReverse);
	return true;
}

void AFighterActor::PoseAnim(UAnimSequence* Anim, float Seconds, bool bLoop, bool bReverse)
{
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
	if (bReverse) Time = Length - Time;
	Mannequin->SetPosition(FMath::Clamp(Time, 0.f, FMath::Max(Length - 0.001f, 0.f)), false);
}

void AFighterActor::UpdateFromState(const Fc::Fighter& F, int32 MatchFrame, const Fc::MoveDef* Move, bool bHitFlash,
	const FString* MoveClip, int32 ClipHitPct)
{
	// Поворот считается из единичного вектора симуляции; float здесь можно — это только картинка.
	const float Yaw = FMath::RadiansToDegrees(FMath::Atan2((float)F.FaceY, (float)F.FaceX));
	SetActorLocationAndRotation(ToWorld(F.X, F.Y, F.Z), FRotator(0.f, Yaw, 0.f));

	if (Body3D != EBody::Placeholder)
	{
		UpdateMannequin(F, MatchFrame, Move, MoveClip, ClipHitPct);
		UpdateAccessories();
		if (bHitFlash != bFlashApplied) ApplyPaint(bHitFlash);
	}
	else UpdatePlaceholder(F);
}

// Поза по номеру кадра: клип выбирается по состоянию, время в клипе — по кадрам симуляции.
// Так картинка всегда совпадает с хитбоксами и переживает откат: одинаковое состояние — одинаковая поза.
void AFighterActor::UpdateMannequin(const Fc::Fighter& F, int32 MatchFrame, const Fc::MoveDef* Move, const FString* MoveClip, int32 ClipHitPct)
{
	const float Loop = MatchFrame * kFrame;
	const bool bFwd = (F.PrevIn & Fc::In_Fwd) != 0, bBack = (F.PrevIn & Fc::In_Back) != 0;
	const bool bRich = (Body3D == EBody::Quaternius); // есть присед, блок, подъём, перекат
	float ScaleZ = 1.f;
	float Lie = 0.f; // 0 — стоит, 1 — уложен поворотом (когда лежачего клипа нет)
	// Лежачие клипы кладут тело позади корня, а хёртбокс лежачего в симуляции — вокруг точки бойца:
	// сдвигаем картинку вперёд на столько, на сколько середина тела в клипе уходит назад (измерено в Blender).
	float LieShiftCm = 0.f;
	const float kSquash = 0.62f; // запасной «присед» сжатием, если клипа приседа нет

	switch (F.State)
	{
	case Fc::St_Idle:
		// боевая стойка и шаги в ней; если таких клипов у модели нет — обычная ходьба
		if (bFwd) { if (!PoseNamed(TEXT("Stance_Step"), Loop, true)) Pose(C_WalkFwd, Loop, true); }
		else if (bBack) { if (!PoseNamed(TEXT("Stance_Step"), Loop, true, true)) Pose(C_WalkBack, Loop, true, bRich); }
		else if (!PoseNamed(TEXT("Stance_Loop"), Loop, true)) Pose(C_Idle, Loop, true);
		break;

	case Fc::St_Crouch:
		if (PoseNamed(TEXT("Stance_Crouch"), Loop, true)) {}
		else if (bRich) Pose(C_Crouch, Loop, true);
		else { Pose(C_Idle, Loop, true); ScaleZ = kSquash; }
		break;

	case Fc::St_Dash:
		// рывок — один длинный скользящий шаг на всё его время; бег остаётся бегом
		if (UAnimSequence* Dash = NamedClip(TEXT("Stance_Dash"))) PoseAnim(Dash, Dash->GetPlayLength() * FMath::Min((float)F.StateFrame / (float)Fc::kDashFrames, 1.f), false);
		else Pose(C_JogFwd, Loop, true);
		break;

	case Fc::St_Run:
		Pose(C_JogFwd, Loop, true);
		break;

	case Fc::St_Backdash:
		if (UAnimSequence* Hop = NamedClip(TEXT("Stance_Backdash"))) PoseAnim(Hop, Hop->GetPlayLength() * FMath::Min((float)F.StateFrame / (float)Fc::kBackdashFrames, 1.f), false);
		else Pose(C_JogBack, Loop, true, bRich);
		break;

	case Fc::St_Sidestep:
	case Fc::St_Sidewalk:
		if (!PoseNamed(TEXT("Stance_Side"), Loop * 1.6f, true, F.SideSign < 0)) Pose(F.SideSign > 0 ? C_WalkRight : C_WalkLeft, Loop * 1.5f, true);
		break;

	case Fc::St_Roll:
		if (bRich) Pose(C_Roll, ClipLength(C_Roll) * (float)F.StateFrame / (float)Fc::kRollFrames, false);
		else { Pose(C_Idle, 0.f, false); Lie = 1.f; }
		break;

	case Fc::St_Attack:
		if (Move)
		{
			// Клип растягивается на весь приём: кадр N приёма — доля N / Total клипа.
			const int32 Total = FMath::Max(Fc::MoveTotalFrames(*Move), 1);
			if (UAnimSequence* Named = MoveClip ? NamedClip(*MoveClip) : nullptr)
			{
				// Клип из таблицы приёмов. Момент удара в клипе совмещается с первым активным кадром:
				// замах идёт Startup кадров, возврат — всё остальное.
				const float Length = Named->GetPlayLength();
				const float Hit = FMath::Clamp(ClipHitPct * 0.01f, 0.f, 0.95f);
				const int32 Startup = FMath::Clamp(Move->Startup, 1, Total);
				float T = (float)F.MoveFrame / (float)Total;
				if (Hit > 0.f)
				{
					T = (F.MoveFrame <= Startup)
						? Hit * (float)F.MoveFrame / (float)Startup
						: Hit + (1.f - Hit) * (float)(F.MoveFrame - Startup) / (float)FMath::Max(Total - Startup, 1);
				}
				PoseAnim(Named, Length * T, false);
				break;
			}
			const bool bLeg = (Move->Buttons & (Fc::In_3 | Fc::In_4)) != 0;
			EClip Clip = C_Attack1;
			if (Move->Level == Fc::Lv_Throw) Clip = C_Attack3;
			else if (Move->Hitstop >= Fc::kHeavyHitstop) Clip = C_AttackHeavy;
			else if (bLeg) Clip = bRich ? C_Hook : C_Attack2;       // ударов ногами в бесплатных наборах нет
			else if (Move->Buttons & Fc::In_2) Clip = bRich ? C_Attack2 : C_Attack1;
			Pose(Clip, ClipLength(Clip) * (float)F.MoveFrame / (float)Total, false);
			if (Move->LowStance && !bRich) ScaleZ = kSquash;
		}
		break;

	case Fc::St_ThrowHold:
		if (UAnimSequence* Hold = NamedClip(ThrowVariant ? TEXT("Throw_Hold2") : TEXT("Throw_Hold"))) PoseAnim(Hold, Hold->GetPlayLength() * ThrowPhase, false);
		else if (UAnimSequence* Grab = NamedClip(TEXT("Grab"))) PoseAnim(Grab, Grab->GetPlayLength() * 0.45f, false); // руки на сопернике
		else Pose(C_Attack3, FMath::Min(F.StateFrame * kFrame * 1.5f, ClipLength(C_Attack3)), false);
		break;

	case Fc::St_HitStun:
	{
		// реакция растянута на всё оглушение: к его концу боец снова в стойке
		const TCHAR* Name = (IncomingLevel == Fc::Lv_Low) ? TEXT("Stance_HitLow") : (IncomingLevel == Fc::Lv_Mid) ? TEXT("Stance_HitMid") : TEXT("Stance_HitHigh");
		UAnimSequence* Hit = NamedClip(Name);
		// не меньше 8% клипа: поза удара видна уже на кадрах хитстопа, а не после него
		const float Part = FMath::Max((float)F.StateFrame / (float)FMath::Max(F.StateFrame + F.Stun, 1), 0.08f);
		if (Hit) PoseAnim(Hit, Hit->GetPlayLength() * Part, false);
		else Pose(C_HitLight, 0.12f, false);
		break;
	}

	case Fc::St_Thrown:
		if (UAnimSequence* Bent = NamedClip(ThrowVariant ? TEXT("Thrown2") : TEXT("Thrown"))) PoseAnim(Bent, Bent->GetPlayLength() * ThrowPhase, false);
		else Pose(C_HitLight, 0.12f, false);
		break;

	case Fc::St_BlockStun:
		if (PoseNamed(F.Crouching ? TEXT("Stance_CrouchBlock") : TEXT("Stance_Block"), F.StateFrame * kFrame, false)) {}
		else if (bRich)
		{
			if (F.Crouching) Pose(C_Crouch, Loop, true);
			else Pose(C_Block, ClipLength(C_Block) * 0.4f, false);
		}
		else
		{
			Pose(C_HitLight, 0.04f, false);
			if (F.Crouching) ScaleZ = kSquash;
		}
		break;

	case Fc::St_Spin:
	case Fc::St_WallSplat:
	case Fc::St_CrowdBounce:
		// у Quaternius «тяжёлый» клип — падение навзничь, а закрученный и прибитый к стене стоят: берём удар в голову
		if (UAnimSequence* Reel = NamedClip(TEXT("Stance_HitHigh"))) PoseAnim(Reel, Reel->GetPlayLength() * 0.2f, false); // голова откинута, руки раскрыты
		else if (bRich) Pose(C_HitMedium, ClipLength(C_HitMedium) * 0.4f, false);
		else Pose(C_HitHeavy, 0.2f, false);
		break;

	case Fc::St_Recover:
	{
		// после своего броска — довод движения: из разворота обратно в стойку
		const int32 SinceThrow = MatchFrame - F.LastHitFrame;
		UAnimSequence* End = (F.LastHitResult == Fc::Hr_Throw && SinceThrow >= 0 && SinceThrow < Fc::kThrowRecover) ? NamedClip(ThrowVariant ? TEXT("Throw_End2") : TEXT("Throw_End")) : nullptr;
		if (End) { PoseAnim(End, End->GetPlayLength() * (float)SinceThrow / (float)Fc::kThrowRecover, false); break; }
		if (!PoseNamed(TEXT("Stance_Loop"), Loop, true)) Pose(C_HitMedium, 0.1f, false);
		break;
	}

	case Fc::St_Air:
		// Поза в воздухе читается из скорости: летит вверх — прогнулся, на вершине — расслаблен, падает — сложился.
		// Каждый удар по летящему снова подбрасывает его, и тело само возвращается в прогиб.
		if (UAnimSequence* Arc = NamedClip(TEXT("Air_Arc")))
		{
			UAnimSequence* Launch = NamedClip(TEXT("Air_Launch"));
			const float kTumbleMm = 500.f; // первые полметра подъёма боец ещё переворачивается на спину
			if (Launch && F.ComboHits <= 1 && F.VelZ > 0 && F.Z < kTumbleMm)
			{
				PoseAnim(Launch, Launch->GetPlayLength() * FMath::Clamp((float)F.Z / kTumbleMm, 0.f, 1.f), false);
			}
			else
			{
				const float Part = FMath::Clamp(0.5f - (float)F.VelZ / 160.f, 0.f, 1.f);
				PoseAnim(Arc, Arc->GetPlayLength() * Part, false);
			}
		}
		else Pose(bRich ? C_HitHeavy : C_Fall, bRich ? ClipLength(C_HitHeavy) * 0.5f : Loop, !bRich);
		break;

	case Fc::St_Down:
	case Fc::St_KO:
		if (bRich)
		{
			if (F.State == Fc::St_KO)
			{
				// Нокаут в симуляции — сразу «лежит». Чтобы боец не оказывался на полу за один кадр, картинка
				// помнит, когда и откуда он упал: из полёта — шлепок об пол, со стойки — падение навзничь.
				if (KoSinceFrame < 0 || MatchFrame < KoSinceFrame)
				{
					KoSinceFrame = MatchFrame;
					bKoFromFall = (ShownState == Fc::St_Air || ShownState == Fc::St_Down || ShownState == Fc::St_Thrown);
				}
				const float Since = (MatchFrame - KoSinceFrame) * kFrame;
				UAnimSequence* Land = bKoFromFall ? NamedClip(TEXT("Down_Land")) : nullptr;
				if (Land)
				{
					const float Time = FMath::Min(Since, Land->GetPlayLength());
					PoseAnim(Land, Time, false);
					LieShiftCm = 16.f * Time / FMath::Max(Land->GetPlayLength(), 0.01f);
				}
				else
				{
					const float Length = ClipLength(C_Death);
					const float Time = FMath::Min(Since * 1.4f, Length);
					Pose(C_Death, Time, false);
					LieShiftCm = 47.f * Time / FMath::Max(Length, 0.01f);
				}
			}
			else if (UAnimSequence* Land = NamedClip(TEXT("Down_Land")))
			{
				// шлепок об пол и отскок; клип кончается первым кадром подъёма — подъём начнётся без скачка
				const float Time = FMath::Min(F.StateFrame * kFrame, Land->GetPlayLength());
				PoseAnim(Land, Time, false);
				LieShiftCm = 16.f * Time / FMath::Max(Land->GetPlayLength(), 0.01f);
			}
			else { Pose(C_GetUp, 0.f, false); LieShiftCm = 16.f; }
		}
		else { Pose(C_Idle, 0.f, false); Lie = 1.f; }
		break;

	case Fc::St_GetUp:
	{
		const float T = FMath::Clamp((float)F.StateFrame / (float)Fc::kGetUpFrames, 0.f, 1.f);
		if (bRich) { Pose(C_GetUp, ClipLength(C_GetUp) * T, false); LieShiftCm = 16.f * (1.f - T); }
		else { Pose(C_Idle, 0.f, false); Lie = 1.f - T; }
		break;
	}

	default:
		if (!PoseNamed(TEXT("Stance_Loop"), Loop, true)) Pose(C_Idle, Loop, true);
		break;
	}

	if (F.State != Fc::St_KO) KoSinceFrame = -1;
	ShownState = F.State;

	Mannequin->SetRelativeScale3D(FVector(1.f, 1.f, ScaleZ));

	// Запасной способ уложить фигуру, когда лежачего клипа нет: поворот вокруг поперечной оси.
	const FQuat Upright = FRotator(0.f, -90.f, 0.f).Quaternion();
	const FQuat Lying = FQuat(FVector::YAxisVector, -HALF_PI) * Upright;
	Mannequin->SetRelativeLocationAndRotation(FMath::Lerp(FVector(LieShiftCm, 0.f, 0.f), FVector(90.f, 0.f, 22.f), Lie), FQuat::Slerp(Upright, Lying, Lie));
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
