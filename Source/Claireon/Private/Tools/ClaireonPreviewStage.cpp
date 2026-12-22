// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonPreviewStage.h"
#include "Animation/AnimSequenceBase.h"
#include "Animation/Skeleton.h"
#include "Components/DecalComponent.h"
#include "Components/ShapeComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "ContentStreaming.h"
#include "Engine/Blueprint.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureCube.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraSystem.h"
#include "NiagaraWorldManager.h"

template <class T>
T* FClaireonPreviewStage::Add(const FTransform& Place)
{
	T* Component = NewObject<T>(GetTransientPackage(), NAME_None, RF_Transient);
	Scene.AddComponent(Component, Place);
	Shown.Emplace(Component);
	return Component;
}

bool FClaireonPreviewStage::Open(UObject* Asset, const FString& Shape, const FString& Background, FString& OutError)
{
	Scene.SetSkyCubemap(LoadObject<UTextureCube>(nullptr, TEXT("/Engine/EditorMaterials/AssetViewer/EpicQuadPanorama_CC+EV1.EpicQuadPanorama_CC+EV1")));
	// The ball that is the background would hide the sky
	Scene.SkyLight->SetCastShadows(false);
	Scene.SetLightBrightness(2.2f);
	Scene.SetLightDirection(FRotator(-40.0f, -100.0f, 0.0f));

	const bool bEffect = Asset->IsA<UNiagaraSystem>();
	const TCHAR* Cube = Background == TEXT("sky") ? TEXT("/Engine/EditorMaterials/AssetViewer/EpicQuadPanorama_CC+EV1.EpicQuadPanorama_CC+EV1")
		: Background == TEXT("grey") || (Background.IsEmpty() && !bEffect) ? TEXT("/Engine/EngineResources/GrayDarkTextureCube.GrayDarkTextureCube") : nullptr;
	if (Cube)
	{
		UMaterialInstanceDynamic* Paint = UMaterialInstanceDynamic::Create(LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EditorMaterials/AssetViewer/M_SkyBox.M_SkyBox")), GetTransientPackage());
		Paint->SetTextureParameterValue(TEXT("SkyBox"), LoadObject<UTextureCube>(nullptr, Cube));
		UStaticMeshComponent* Sky = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		Sky->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/EditorMeshes/AssetViewer/Sphere_inversenormals.Sphere_inversenormals")));
		Sky->SetMaterial(0, Paint);
		Sky->SetCastShadow(false);
		Scene.AddComponent(Sky, FTransform(FQuat::Identity, FVector::ZeroVector, FVector(2000.0)));
	}

	if (Asset->IsA<UMaterialInterface>())
	{
		return OpenMaterial(Asset, Shape, OutError);
	}
	if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
	{
		Add<UStaticMeshComponent>()->SetStaticMesh(Mesh);
		return true;
	}
	if (UNiagaraSystem* System = Cast<UNiagaraSystem>(Asset))
	{
		System->WaitForCompilationComplete(true, false);
		UNiagaraComponent* Effect = NewObject<UNiagaraComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		Effect->SetAsset(System);
		Effects.Emplace(Effect);
		Shown.Emplace(Effect);
		DefaultView.Pitch = -10.0f;
	}
	UAnimSequenceBase* Animation = Cast<UAnimSequenceBase>(Asset);
	USkeletalMesh* Body = Cast<USkeletalMesh>(Asset);
	if (USkeleton* Skeleton = Animation ? Animation->GetSkeleton() : Cast<USkeleton>(Asset))
	{
		Body = Animation ? Animation->GetPreviewMesh() : nullptr;
		Body = Body ? Body : Skeleton->GetPreviewMesh(true);
		if (!Body)
		{
			OutError = FString::Printf(TEXT("no mesh uses the skeleton %s"), *Skeleton->GetPathName());
			return false;
		}
	}
	if (Body)
	{
		Animated.Reset(Add<USkeletalMeshComponent>());
		Animated->SetSkeletalMeshAsset(Body);
		Animated->bEnableUpdateRateOptimizations = false;
		if (Animation)
		{
			Animated->PlayAnimation(Animation, false);
		}
		return true;
	}
	if (Shown.IsEmpty() && !OpenActor(Asset, OutError))
	{
		return false;
	}

	// The effects run on their own and only as far as they are told to
	for (const TStrongObjectPtr<UNiagaraComponent>& Effect : Effects)
	{
		Effect->SetAllowScalability(false);
		Effect->SetForceSolo(true);
		Effect->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
		Effect->SetCanRenderWhileSeeking(true);
		Effect->SetMaxSimTime(0.0f);
		Effect->SetSeekDelta(1.0f / 60.0f);
		if (!Actor)
		{
			Scene.AddComponent(Effect.Get(), FTransform::Identity);
		}
		Effect->Activate(true);
	}
	return true;
}

bool FClaireonPreviewStage::OpenMaterial(UObject* Asset, const FString& Shape, FString& OutError)
{
	UMaterialInterface* Material = CastChecked<UMaterialInterface>(Asset);
	const EMaterialDomain Domain = Material->GetMaterial()->MaterialDomain;
	if (Domain != MD_Surface && Domain != MD_DeferredDecal)
	{
		OutError = FString::Printf(TEXT("a material of the domain %s has no surface"), *StaticEnum<EMaterialDomain>()->GetNameStringByValue(Domain));
		return false;
	}
	const bool bDecal = Domain == MD_DeferredDecal;
	const FString Name = bDecal ? TEXT("Plane") : Shape.IsEmpty() ? TEXT("Sphere") : *Shape;
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, Shape.StartsWith(TEXT("/")) ? *Shape : *FString::Printf(TEXT("/Engine/BasicShapes/%s.%s"), *Name, *Name));
	if (!Mesh)
	{
		OutError = FString::Printf(TEXT("there is no static mesh '%s', a shape is sphere, cube, plane, cylinder or the path of a mesh"), *Shape);
		return false;
	}
	UStaticMeshComponent* Body = Add<UStaticMeshComponent>();
	Body->SetStaticMesh(Mesh);
	DefaultZoom = Shape.StartsWith(TEXT("/")) ? 1.0f : Name == TEXT("Cube") ? 1.1f : 1.5f;
	if (Name == TEXT("Plane") && !Shape.StartsWith(TEXT("/")))
	{
		DefaultView = FRotator(-90.0f, -90.0f, 0.0f);
	}
	if (bDecal)
	{
		UDecalComponent* Decal = NewObject<UDecalComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		Decal->SetDecalMaterial(Material);
		Decal->DecalSize = FVector(20.0, 50.0, 50.0);
		Scene.AddComponent(Decal, FTransform(FRotator(-90.0f, 0.0f, 0.0f)));
		return true;
	}
	for (int32 Slot = 0; Slot < Body->GetNumMaterials(); ++Slot)
	{
		Body->SetMaterial(Slot, Material);
	}
	return true;
}

bool FClaireonPreviewStage::OpenActor(UObject* Asset, FString& OutError)
{
	const UBlueprint* Blueprint = Cast<UBlueprint>(Asset);
	UClass* Class = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
	if (!Class || !Class->IsChildOf<AActor>())
	{
		OutError = FString::Printf(TEXT("a %s has no picture, there are ones of materials, meshes, animations, Niagara systems, textures and Actor Blueprints"), *Asset->GetClass()->GetName());
		return false;
	}
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags = RF_Transient;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Actor.Reset(Scene.GetWorld()->SpawnActor<AActor>(Class, FTransform::Identity, Parameters));
	if (!Actor)
	{
		OutError = FString::Printf(TEXT("%s could not be placed"), *Class->GetName());
		return false;
	}
	for (UActorComponent* Component : Actor->GetComponents())
	{
		UPrimitiveComponent* Body = Cast<UPrimitiveComponent>(Component);
		if (Body && Body->IsVisible() && !Body->bHiddenInGame && !Body->IsA<UShapeComponent>())
		{
			Shown.Emplace(Body);
		}
		if (UNiagaraComponent* Effect = Cast<UNiagaraComponent>(Component))
		{
			Effects.Emplace(Effect);
		}
	}
	if (Shown.IsEmpty())
	{
		OutError = FString::Printf(TEXT("%s has no visible component"), *Class->GetName());
		return false;
	}
	return true;
}

void FClaireonPreviewStage::LoadTextures()
{
	TArray<UTexture*> Textures;
	for (const TStrongObjectPtr<UPrimitiveComponent>& Component : Shown)
	{
		TArray<UTexture*> Used;
		Component->GetUsedTextures(Used, GetCachedScalabilityCVars().MaterialQualityLevel);
		Textures.Append(Used);
	}
	for (UTexture* Texture : Textures)
	{
		if (Texture)
		{
			Texture->SetForceMipLevelsToBeResident(30.0f);
		}
	}
	if (!Textures.IsEmpty())
	{
		IStreamingManager::Get().StreamAllResources(5.0f);
	}
}

void FClaireonPreviewStage::SetTime(const float Seconds)
{
	UWorld* World = Scene.GetWorld();
	World->TimeSeconds = Seconds;
	World->UnpausedTimeSeconds = Seconds;
	World->RealTimeSeconds = Seconds;
	World->DeltaRealTimeSeconds = 1.0f / 60.0f;
	World->DeltaTimeSeconds = 1.0f / 60.0f;
	World->Tick(LEVELTICK_PauseTick, 0.0f);
	for (const TStrongObjectPtr<UNiagaraComponent>& Effect : Effects)
	{
		if (Seconds < Effect->GetDesiredAge())
		{
			Effect->ReinitializeSystem();
		}
		Effect->SeekToDesiredAge(Seconds);
		Effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
	}
	if (Animated)
	{
		Animated->SetPosition(Seconds, false);
		Animated->TickAnimation(0.0f, false);
		Animated->RefreshBoneTransforms();
		Animated->UpdateBounds();
		Animated->MarkRenderTransformDirty();
		Animated->MarkRenderDynamicDataDirty();
	}
	World->SendAllEndOfFrameUpdates();
	if (FNiagaraWorldManager* Manager = Effects.IsEmpty() ? nullptr : FNiagaraWorldManager::Get(World))
	{
		Manager->FlushComputeAndDeferredQueues(true);
	}
}

FBox FClaireonPreviewStage::GetBounds() const
{
	FBox Box(ForceInit);
	for (const TStrongObjectPtr<UPrimitiveComponent>& Component : Shown)
	{
		Box += Component->Bounds.GetBox();
	}
	return Box;
}

bool FClaireonPreviewStage::Shoot(const FBox& Box, const FRotator& View, const float Zoom, const int32 Size, FImage& OutImage)
{
	UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
	Target->InitCustomFormat(Size * 2, Size * 2, PF_B8G8R8A8, false);
	Target->UpdateResourceImmediate(true);

	if (!Capture)
	{
		Capture.Reset(NewObject<USceneCaptureComponent2D>(GetTransientPackage(), NAME_None, RF_Transient));
		Capture->bCaptureEveryFrame = false;
		Capture->bCaptureOnMovement = false;
		Capture->CaptureSource = SCS_FinalColorLDR;
		Capture->FOVAngle = 30.0f;
		// The same asset gives the same picture, whatever the project has for its levels
		Capture->ShowFlags.SetMotionBlur(false);
		Capture->ShowFlags.SetFog(false);
		Capture->ShowFlags.SetLumenGlobalIllumination(false);
		Capture->ShowFlags.SetLumenReflections(false);
		Capture->PostProcessSettings.bOverride_DynamicGlobalIlluminationMethod = true;
		Capture->PostProcessSettings.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::None;
		Capture->PostProcessSettings.bOverride_ReflectionMethod = true;
		Capture->PostProcessSettings.ReflectionMethod = EReflectionMethod::None;
		Capture->PostProcessSettings.bOverride_AutoExposureMethod = true;
		Capture->PostProcessSettings.AutoExposureMethod = AEM_Manual;
		Capture->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
		Capture->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
		Capture->PostProcessSettings.bOverride_AutoExposureBias = true;
		Capture->PostProcessSettings.AutoExposureBias = 0.0f;
		Capture->PostProcessSettings.bOverride_VignetteIntensity = true;
		Capture->PostProcessSettings.VignetteIntensity = 0.0f;
		Scene.AddComponent(Capture.Get(), FTransform::Identity);
	}
	const double Radius = FMath::Max(Box.GetExtent().Size(), 1.0);
	const double Distance = Radius / FMath::Sin(FMath::DegreesToRadians(15.0)) / FMath::Max(Zoom, 0.01f);
	Capture->SetWorldLocationAndRotation(Box.GetCenter() - View.Vector() * Distance, View);
	Capture->TextureTarget = Target;
	Scene.UpdateCaptureContents();
	Scene.GetWorld()->SendAllEndOfFrameUpdates();
	Capture->CaptureScene();
	Capture->TextureTarget = nullptr;

	FImage Big;
	if (!FImageUtils::GetRenderTargetImage(Target, Big))
	{
		return false;
	}
	Big.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	for (FColor& Pixel : Big.AsBGRA8())
	{
		Pixel.A = 255;
	}
	FImageCore::ResizeImageAllocDest(Big, OutImage, Size, Size);
	return true;
}
