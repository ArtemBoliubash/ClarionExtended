// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonMaterialTool_GetText.h"
#include "Tools/ClaireonMaterialScript.h"
#include "Tools/ClaireonMaterialTool_ApplyDelta.h"
#include "Tools/FToolSchemaBuilder.h"

FString ClaireonMaterialTool_GetText::GetDescription() const
{
	return TEXT("Read the graph of a material or a material function as short text: changed properties of the asset, 'BaseColor <- #id.RGB' "
				"for its outputs, then 'Class #id' for every expression with its changed values and 'Input <- #id' links. The same text is the "
				"script of material_apply_delta. Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonMaterialTool_GetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Material or material function asset path"), true);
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
	Data->SetStringField(TEXT("text"), FClaireonMaterialScript(Asset).Write());
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *Asset->GetName()));
}
