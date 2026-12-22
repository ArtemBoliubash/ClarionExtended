// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonStateTreeTool_GetText.h"
#include "Tools/ClaireonStateTreeHelpers.h"
#include "Tools/ClaireonStateTreeScript.h"
#include "Tools/FToolSchemaBuilder.h"
#include "StateTree.h"
#include "StateTreeEditorData.h"

FString ClaireonStateTreeTool_GetText::GetDescription() const
{
	return TEXT("Read a State Tree as short indented text: parameters, global tasks and evaluators, then every state as 'State as Name #id' with its "
				"conditions, tasks, transitions and child states, changed values only, bindings as 'Property <- #id.Property'. The same text is the "
				"script of statetree_apply_delta. Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonStateTreeTool_GetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("State Tree asset path"), true);
	return S.Build();
}

IClaireonTool::FToolResult ClaireonStateTreeTool_GetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Path;
	FString Error;
	Arguments->TryGetStringField(TEXT("asset_path"), Path);
	UStateTree* Tree = ClaireonStateTreeHelpers::LoadStateTreeAsset(Path, Error);
	if (!Tree || !ClaireonStateTreeHelpers::GetEditorData(Tree, Error))
	{
		return MakeErrorResult(Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("text"), FClaireonStateTreeScript(Tree).Write());
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *Tree->GetName()));
}
