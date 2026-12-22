// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Materials/MaterialParameters.h"

struct FMaterialLayersFunctions;
struct FStaticSwitchParameter;
class UMaterialInstanceConstant;

/** Parent, overridden parameters and material layers of a material instance as text, read and edited in the same form */
class FClaireonMaterialInstanceScript
{
public:
	/** Original is the asset when InInstance is a copy that takes the errors of a script */
	explicit FClaireonMaterialInstanceScript(UMaterialInstanceConstant* InInstance, const UMaterialInstanceConstant* InOriginal = nullptr);

	/** With bAll the parameters the instance does not set are there as comments */
	FString Write(bool bAll) const;
	/** Runs the script, stops at the first error. Shaders are not updated here */
	bool Run(const FString& Script, FString& OutError);
	FString Report() const;
	/** Whether the script changed something the shaders are made from */
	bool NeedsShaders() const { return bShaders; }

	/** 'Layer[1] = Layer, Blend, "Name", hidden' of a layer stack */
	static FString WriteLayer(const FMaterialLayersFunctions& Layers, int32 Index);
	/** Runs a 'Layer[1] = ...' or 'del Layer[1]' line, OutRemoved is the index of a layer that is gone */
	static bool RunLayer(FMaterialLayersFunctions& Layers, const FString& Line, int32& OutRemoved, FString& OutError);
	static bool IsLayerLine(const FString& Line);

private:
	struct FParameter
	{
		FMaterialParameterInfo Info;
		FMaterialParameterMetadata Meta;
	};

	void FindParameters();
	/** Lines of the parameters of the material, a layer or a blend */
	void WriteParameters(EMaterialParameterAssociation Association, int32 Index, const FString& Indent, bool bAll, FString& Out) const;
	static FString ValueText(const FMaterialParameterMetadata& Meta);
	static bool ParseValue(const FString& Text, FMaterialParameterValue& Value);
	/** Parameters a line names, a switch and a texture can share a name. Inside of a layer 'Blend.Name' is one of its blend */
	TArray<FParameter> Find(const FString& Name, int32 Layer) const;
	/** Sets the first of them that takes the value */
	bool SetParameter(const TArray<FParameter>& Found, const FString& Text, FString& OutError);
	void ResetParameter(const FParameter& Parameter);
	bool SetParent(const FString& Path, FString& OutError);
	/** Sets 'BasePropertyOverrides.Name', or lets the parent decide again for an empty value */
	bool SetOverride(const FString& Name, const FString& Value, FString& OutError);
	TArray<FStaticSwitchParameter>& Switches() const;

	UMaterialInstanceConstant* Instance;
	const UMaterialInstanceConstant* Original;
	TArray<FParameter> Parameters;
	int32 ValuesSet = 0;
	int32 Reset = 0;
	int32 LayersSet = 0;
	bool bShaders = false;
};
