#include "FighterActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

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
}

void AFighterActor::SetBaseColor(const FLinearColor& InColor)
{
	BaseColor = InColor;
	if (!Material)
	{
		UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
		if (!Parent) return;
		Material = UMaterialInstanceDynamic::Create(Parent, this);
		Body->SetMaterial(0, Material);
		Head->SetMaterial(0, Material);
		Nose->SetMaterial(0, Material);
	}
	Material->SetVectorParameterValue(TEXT("Color"), BaseColor);
}

void AFighterActor::UpdateFromState(const Fc::Fighter& F)
{
	// Поворот считается из единичного вектора симуляции; float здесь можно — это только картинка.
	const float Yaw = FMath::RadiansToDegrees(FMath::Atan2((float)F.FaceY, (float)F.FaceX));
	SetActorLocationAndRotation(ToWorld(F.X, F.Y, F.Z), FRotator(0.f, Yaw, 0.f));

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
