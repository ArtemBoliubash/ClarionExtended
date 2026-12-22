// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkeletalMeshComponent.h"
#include "NiagaraComponent.h"
#include "PreviewScene.h"
#include "UObject/StrongObjectPtr.h"

struct FImage;

/** An own small world with one asset in it that can be photographed */
class FClaireonPreviewStage
{
public:
	/** Puts the asset into the world, false when it has nothing to show there */
	bool Open(UObject* Asset, const FString& Shape, const FString& Background, FString& OutError);

	/** Loads the textures of the asset in full size */
	void LoadTextures();

	/** Moves effects, animations and material time to this second */
	void SetTime(float Seconds);

	/** Size of the asset as it is now */
	FBox GetBounds() const;

	/** One picture of a box from a direction */
	bool Shoot(const FBox& Box, const FRotator& View, float Zoom, int32 Size, FImage& OutImage);

	/** A ball is much smaller than its box */
	float DefaultZoom = 1.0f;

	/** The view that shows most of this asset */
	FRotator DefaultView = FRotator(-20.0f, -135.0f, 0.0f);

private:
	bool OpenMaterial(UObject* Asset, const FString& Shape, FString& OutError);
	bool OpenActor(UObject* Asset, FString& OutError);

	template <class T>
	T* Add(const FTransform& Place = FTransform::Identity);

	FPreviewScene Scene;
	TArray<TStrongObjectPtr<UPrimitiveComponent>> Shown;
	TArray<TStrongObjectPtr<UNiagaraComponent>> Effects;
	TStrongObjectPtr<USkeletalMeshComponent> Animated;
	TStrongObjectPtr<USceneCaptureComponent2D> Capture;
	TStrongObjectPtr<AActor> Actor;
};
