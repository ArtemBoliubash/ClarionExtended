// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonBehaviorTreeTool_GetText.h"
#include "Tools/ClaireonBehaviorTreeHelpers.h"
#include "Tools/ClaireonBehaviorTreeScript.h"
#include "Tools/FToolSchemaBuilder.h"
#include "BehaviorTree/BehaviorTree.h"

FString ClaireonBehaviorTreeTool_GetText::GetDescription() const
{
	return TEXT("Read a Behavior Tree as short indented text: nodes with ids, services and decorators with '@', "
				"properties that differ from the defaults. The same text is the script of behaviortree_apply_delta. "
				"Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonBehaviorTreeTool_GetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Behavior Tree asset path"), true);
	return S.Build();
}

IClaireonTool::FToolResult ClaireonBehaviorTreeTool_GetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Error;
	UBehaviorTree* Tree = ClaireonBehaviorTreeHelpers::LoadBehaviorTreeAsset(Arguments->GetStringField(TEXT("asset_path")), Error);
	if (!Tree)
	{
		return MakeErrorResult(Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("text"), FClaireonBehaviorTreeScript(Tree).Write());
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *Tree->GetName()));
}
