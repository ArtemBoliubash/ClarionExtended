// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonPCGTool_GetText.h"
#include "Tools/ClaireonPCGScript.h"
#include "Tools/ClaireonPCGTool_ApplyDelta.h"
#include "Tools/FToolSchemaBuilder.h"

#include "PCGGraph.h"

FString ClaireonPCGTool_GetText::GetDescription() const
{
	return TEXT("Read a PCG graph as short text: 'Parameters.Name:type = value' of the graph, then 'Class #id' for every node, sources first, "
				"with its changed values and 'Pin <- #id.Pin' links. The same text is the script of pcg_apply_delta. Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonPCGTool_GetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("PCG graph asset path"), true);
	return S.Build();
}

IClaireonTool::FToolResult ClaireonPCGTool_GetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Error;
	UPCGGraph* Graph = FClaireonPCGTool_ApplyDelta::Load(Arguments, Error);
	if (!Graph)
	{
		return MakeErrorResult(Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("text"), FClaireonPCGScript(Graph).Write());
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *Graph->GetName()));
}
