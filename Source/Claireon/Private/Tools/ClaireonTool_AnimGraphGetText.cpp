// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTool_AnimGraphGetText.h"
#include "Tools/ClaireonAnimScript.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Animation/AnimBlueprint.h"

FString ClaireonTool_AnimGraphGetText::GetDescription() const
{
	return TEXT("Read the anim graphs and state machines of an Anim Blueprint as short text: nodes with their changed settings and bindings, states with their poses, "
				"transitions with their rules. The same text is the script of animbp_apply_delta. Event graphs and functions are read with bp_get_graph. Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonTool_AnimGraphGetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Anim Blueprint asset path"), true);
	S.AddString(TEXT("graph"), TEXT("Only this graph or state machine, a big Anim Blueprint is long as a whole"));
	return S.Build();
}

IClaireonTool::FToolResult ClaireonTool_AnimGraphGetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Error;
	UAnimBlueprint* Blueprint = FClaireonAnimScript::Load(Arguments, Error);
	if (!Blueprint)
	{
		return MakeErrorResult(Error);
	}
	FString Graph;
	Arguments->TryGetStringField(TEXT("graph"), Graph);
	const FString Text = FClaireonAnimScript(Blueprint).Write(Graph);
	if (Text.IsEmpty() && !Graph.IsEmpty())
	{
		return MakeErrorResult(FString::Printf(TEXT("no graph '%s'"), *Graph));
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("text"), Text);
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *Blueprint->GetName()));
}
