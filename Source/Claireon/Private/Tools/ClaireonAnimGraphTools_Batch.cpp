// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonAnimGraphTools_Batch.h"
#include "Tools/ClaireonAnimScript.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Dom/JsonObject.h"

using FToolResult = IClaireonTool::FToolResult;

FString ClaireonAnimGraphTool_ApplyDelta::GetOperation() const { return TEXT("apply_delta"); }

FString ClaireonAnimGraphTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit the anim graphs, state machines and transition rules of an Anim Blueprint with 'script', short indented text. It is the text animbp_get_text shows. An error changes nothing.");
}

TSharedPtr<FJsonObject> ClaireonAnimGraphTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Anim Blueprint asset path"), true);
	S.AddString(TEXT("script"), TEXT("Edits as text, the form animbp_get_text shows. 'graph AnimGraph' has the lines of bp_apply_delta under it: "
		"'idle = AnimGraphNode_SequencePlayer', 'idle.Sequence = /Game/Idle', 'idle.bLoopAnimation = true', 'Output <- idle.Pose' feeds the result, "
		"'n.Alpha <- bind(Movement.Speed)' binds a property, '<- bind(None)' ends it, 'access(Movement.Speed)' reads a path in an expression. "
		"'m = AnimGraphNode_StateMachine' with 'm.Name = Locomotion' makes a state machine. 'machine Locomotion' has under it 'Entry -> Idle', 'state Idle', 'conduit C' and "
		"'alias A' (with 'States = Idle, Run' or 'all'), 'Idle -> Run' (a transition). Under a state 'Output <- p.Pose' and its nodes, under a transition "
		"'Rule <- Speed > 10' or 'Rule = true' and settings like 'CrossfadeDuration = 0.2', 'SharedRules = Name' (transitions with this name have one rule) or 'SharedCrossfade = Name', "
		"with 'LogicType = TLT_Custom' the lines of the blend graph under 'blend'. 'state Idle as Rest' renames, 'del Idle', 'del Idle -> Run'. "
		"'var', 'delvar' and 'default' lines of bp_apply_delta are not indented."), true);
	S.AddBoolean(TEXT("compile"), TEXT("Compile and list errors."));
	S.AddBoolean(TEXT("save"), TEXT("Compile and save, a read-only file is checked out first. Not saved with compile errors."));
	S.AddBoolean(TEXT("dry_run"), TEXT("Only check it."));
	return S.Build();
}

FToolResult ClaireonAnimGraphTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Script;
	Arguments->TryGetStringField(TEXT("script"), Script);
	return FClaireonAnimScript::Apply(Arguments, Script);
}
