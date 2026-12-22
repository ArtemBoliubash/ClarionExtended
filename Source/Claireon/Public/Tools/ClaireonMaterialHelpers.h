// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "SceneTypes.h"                 // EMaterialProperty, EMaterialShadingModel
#include "Engine/EngineTypes.h"         // EBlendMode
#include "Materials/MaterialInterface.h" // EMaterialParameterType (transitively via MaterialTypes.h)

class UMaterial;
class UMaterialExpression;
class UMaterialInstanceConstant;
class UTexture;

/** Finds material expression classes and sets shading models */
namespace ClaireonMaterialHelpers
{
	// ------------------------------------------------------------------
	// Expression class + identifier resolution
	// ------------------------------------------------------------------

	/** Fuzzy match a UMaterialExpression subclass by full, partial, or short name. */
	UClass* ResolveExpressionClass(const FString& ClassName, FString& OutError);

	// ------------------------------------------------------------------
	// Root properties
	// ------------------------------------------------------------------

	bool SetShadingModel(UMaterial* Material, EMaterialShadingModel NewModel, FString& OutError);

} // namespace ClaireonMaterialHelpers
