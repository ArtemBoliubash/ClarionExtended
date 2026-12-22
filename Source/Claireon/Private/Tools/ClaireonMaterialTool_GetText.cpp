// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonMaterialTool_GetText.h"
#include "Tools/ClaireonMaterialInstanceScript.h"
#include "Tools/ClaireonMaterialScript.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Tools/ClaireonMaterialTool_ApplyDelta.h"
#include "Tools/FToolSchemaBuilder.h"

FString ClaireonMaterialTool_GetText::GetDescription() const
{
	return TEXT("Read a material, a material function or a material instance as short text. A material shows the changed properties of the asset, 'BaseColor <- #id.RGB' "
				"for its outputs, then 'Class #id' for every expression with its changed values and 'Input <- #id' links. The same text is the "
				"script of material_apply_delta. A material instance shows its parent, overrides, parameters and material layers. Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonMaterialTool_GetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Material, material function or material instance asset path"), true);
	S.AddBoolean(TEXT("all"), TEXT("Instance: also list the parameters it does not set, as comments."));
	return S.Build();
}

IClaireonTool::FToolResult ClaireonMaterialTool_GetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Error;
	UObject* Asset = FClaireonMaterialTool_ApplyDelta::Load(Arguments, Error);
	if (!Asset)
	{
		return MakeErrorResult(Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	bool bAll = false;
	Arguments->TryGetBoolField(TEXT("all"), bAll);
	UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(Asset);
	Data->SetStringField(TEXT("text"), Instance ? FClaireonMaterialInstanceScript(Instance).Write(bAll) : FClaireonMaterialScript(Asset).Write());
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *Asset->GetName()));
}
