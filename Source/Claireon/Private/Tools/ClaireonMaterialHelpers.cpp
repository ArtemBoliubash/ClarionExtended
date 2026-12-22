// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonMaterialHelpers.h"

#include "ClaireonPathResolver.h"
#include "ClaireonLog.h"

#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionParameter.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialExpressionStaticComponentMaskParameter.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInterface.h"
#include "MaterialEditingLibrary.h"
#include "MaterialShared.h"
#include "MaterialTypes.h"
#include "RenderUtils.h"
#include "ShaderCompiler.h"
#include "StaticParameterSet.h"
#include "Misc/EngineVersionComparison.h"

#include "Engine/Texture.h"
#include "FileHelpers.h"
#include "HAL/PlatformTime.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

namespace ClaireonMaterialHelpers
{
	namespace ClaireonMaterialHelpers_Private1
	{
		/** Strip common prefixes/suffixes from a material expression class name for short-name display. */
		static FString StripExpressionShortName(const FString& InName)
		{
			FString Out = InName;
			Out.RemoveFromStart(TEXT("U"));
			Out.RemoveFromStart(TEXT("MaterialExpression"));
			return Out.IsEmpty() ? InName : Out;
		}
	} // namespace ClaireonMaterialHelpers_Private1
	using namespace ClaireonMaterialHelpers_Private1;

	// ============================================================================
	// Expression class + identifier resolution
	// ============================================================================

	UClass* ResolveExpressionClass(const FString& ClassName, FString& OutError)
	{
		if (ClassName.IsEmpty())
		{
			OutError = TEXT("Expression class name is empty");
			return nullptr;
		}

		// Build candidate names to try in priority order.
		TArray<FString> Candidates;
		Candidates.Add(ClassName);
		Candidates.Add(FString::Printf(TEXT("U%s"), *ClassName));
		Candidates.Add(FString::Printf(TEXT("MaterialExpression%s"), *ClassName));
		Candidates.Add(FString::Printf(TEXT("UMaterialExpression%s"), *ClassName));

		// Direct lookup by short name first.
		for (const FString& Candidate : Candidates)
		{
			UClass* Found = FindFirstObject<UClass>(*Candidate, EFindFirstObjectOptions::None);
			if (IsValid(Found) && Found->IsChildOf(UMaterialExpression::StaticClass()) && !Found->HasAnyClassFlags(CLASS_Abstract))
			{
				return Found;
			}
		}

		// Fuzzy fallback: scan all subclasses.
		TArray<UClass*> DerivedClasses;
		GetDerivedClasses(UMaterialExpression::StaticClass(), DerivedClasses, true);

		for (UClass* Class : DerivedClasses)
		{
			if (!IsValid(Class) || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
			{
				continue;
			}

			const FString ClassShort = StripExpressionShortName(Class->GetName());
			if (ClassShort.Equals(ClassName, ESearchCase::IgnoreCase) ||
				Class->GetName().Equals(ClassName, ESearchCase::IgnoreCase) ||
				Class->GetName().Equals(FString::Printf(TEXT("MaterialExpression%s"), *ClassName), ESearchCase::IgnoreCase))
			{
				return Class;
			}
		}

		OutError = FString::Printf(TEXT("Could not find UMaterialExpression subclass: %s"), *ClassName);
		return nullptr;
	}

	// ============================================================================
	// Root properties
	// ============================================================================

	bool SetShadingModel(UMaterial* Material, EMaterialShadingModel NewModel, FString& OutError)
	{
		if (!IsValid(Material))
		{
			OutError = TEXT("SetShadingModel: null material");
			return false;
		}

		FProperty* Prop = UMaterial::StaticClass()->FindPropertyByName(TEXT("ShadingModel"));
		if (!Prop)
		{
			OutError = TEXT("SetShadingModel: failed to find ShadingModel property");
			return false;
		}
		Material->PreEditChange(Prop);
		Material->SetShadingModel(NewModel);
		FPropertyChangedEvent Event(Prop);
		Material->PostEditChangeProperty(Event);
		return true;
	}

} // namespace ClaireonMaterialHelpers
