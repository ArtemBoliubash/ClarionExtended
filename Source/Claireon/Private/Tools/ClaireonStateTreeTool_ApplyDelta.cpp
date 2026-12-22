// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonStateTreeTool_ApplyDelta.h"
#include "Tools/FClaireonDeltaApplicator_StateTree.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonStateTreeEditToolBase.h"
#include "Tools/ClaireonStateTreeHelpers.h"
#include "Tools/ClaireonStateTreeScript.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "Logging/TokenizedMessage.h"
#include "ScopedTransaction.h"
#include "StateTree.h"
#include "StateTreeCompilerLog.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeEditorData.h"

FString FClaireonStateTreeTool_ApplyDelta::GetCategory() const { return TEXT("statetree"); }
FString FClaireonStateTreeTool_ApplyDelta::GetOperation() const { return TEXT("apply_delta"); }

FString FClaireonStateTreeTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit a State Tree in one call. Best with 'script', short text that is checked on a copy first. "
				"Without it: apply an atomic batch of StateTree edits in one transactional call. Execution order: "
				"disconnect -> remove -> create -> connect; any phase failure cancels the transaction so "
				"nothing lands. Accepts top-level transitions[] OR phase-4 connections[]; both are unioned "
				"and deduped. Pass session_id for an already open statetree session (statetree_open), or "
				"asset_path for a temporary one.");
}

TSharedPtr<FJsonObject> FClaireonStateTreeTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("session_id"), TEXT("Existing statetree edit session id (mutually exclusive with asset_path)."));
	S.AddString(TEXT("asset_path"), TEXT("StateTree asset path; opens a temporary session if no session_id is provided. Fail-on-missing."));
	S.AddString(TEXT("script"), TEXT("Edits as text, the form statetree_get_text shows, indentation is the tree. 'State as Idle' makes a state, '#Idle' edits it, "
		"under it nodes by class ('StateTreeDelayTask as Wait'), 'Transition' and more states. 'Name = value' sets a value, a transition goes to 'State = #Idle' or 'State = Succeeded', "
		"'Duration <- #Wait.Duration' binds a property ('Duration <- None' cuts it), 'Parameters.Speed:float = 3' makes a parameter. Not indented: global tasks, evaluators, "
		"parameters and 'Schema.X = value'. '#id at 0' moves, 'del #id' removes, '# comment'."));
	S.AddBoolean(TEXT("compile"), TEXT("With script: compile and list messages. Default: false"));
	S.AddBoolean(TEXT("save"), TEXT("With script: save, a read-only file is checked out first. Default: false"));
	S.AddBoolean(TEXT("dry_run"), TEXT("With script: only check it. Default: false"));
	S.AddObject(TEXT("disconnect"), TEXT("Phase 1 entries: transition id strings (removes named transitions)."));
	S.AddObject(TEXT("remove_nodes"), TEXT("Phase 2 entries: {kind: state|evaluator|global_task, id}. 'transition' is rejected here -- use disconnect[]."));
	S.AddObject(TEXT("nodes"), TEXT("Phase 3 entries: kind-tagged union {kind, id, ...kind-specific fields}."));
	S.AddObject(TEXT("connections"), TEXT("Phase 4 entries: transitions {id?, from_state, to_state, trigger?}."));
	S.AddObject(TEXT("transitions"), TEXT("AR4 alternative-shape: top-level transitions[] is unioned with phase-4 connections[]; top-level wins on tie."));
	return S.Build();
}

IClaireonTool::FToolResult FClaireonStateTreeTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Script;
	if (Arguments->TryGetStringField(TEXT("script"), Script) && !Script.IsEmpty())
	{
		FToolResult Result = RunScript(Arguments, Script);
		if (Result.bIsError)
		{
			Result.ErrorMessage = ClaireonTool_ApplyBlueprintDelta::WithCode(Result.ErrorMessage);
		}
		return Result;
	}
	FClaireonDeltaApplicator_StateTree Applicator;
	return Applicator.ApplyDelta(Arguments, TEXT("[Claireon] Apply StateTree Delta (batch)"));
}

IClaireonTool::FToolResult FClaireonStateTreeTool_ApplyDelta::RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script)
{
	FString Error;
	FString Id;
	UStateTree* Tree = nullptr;
	if (Arguments->TryGetStringField(TEXT("session_id"), Id) && !Id.IsEmpty())
	{
		const FStateTreeEditToolData* Session = ClaireonStateTreeEditToolBase::ToolData.Find(Id);
		Tree = Session ? Session->StateTree.Get() : nullptr;
		Error = FString::Printf(TEXT("session_id '%s' not found"), *Id);
	}
	else
	{
		FString Path;
		Arguments->TryGetStringField(TEXT("asset_path"), Path);
		Tree = ClaireonStateTreeHelpers::LoadStateTreeAsset(Path, Error);
	}
	if (!Tree || !ClaireonStateTreeHelpers::GetEditorData(Tree, Error))
	{
		return MakeErrorResult(Error);
	}

	{
		// The copy takes the errors, its undo steps are dropped
		FScopedTransaction Check(NSLOCTEXT("Claireon", "CheckStateTreeScript", "[Claireon] Check Script"));
		const bool bOk = FClaireonStateTreeScript(FClaireonStateTreeScript::MakeCopy(Tree)).Run(Script, Error);
		Check.Cancel();
		if (!bOk)
		{
			return MakeErrorResult(Error + TEXT(" (nothing was changed)"));
		}
	}
	bool bDryRun = false;
	if (Arguments->TryGetBoolField(TEXT("dry_run"), bDryRun) && bDryRun)
	{
		return MakeSuccessResult(MakeShared<FJsonObject>(), TEXT("dry run ok"));
	}

	FClaireonStateTreeScript Runner(Tree);
	{
		const FScopedTransaction Transaction(NSLOCTEXT("Claireon", "ApplyStateTreeScript", "[Claireon] Apply Script"));
		Tree->Modify();
		const bool bOk = Runner.Run(Script, Error);
		Runner.Finish();
		if (!bOk)
		{
			return MakeErrorResult(Error);
		}
	}
	FString Status = Runner.Report();
	bool bCompile = false;
	if (Arguments->TryGetBoolField(TEXT("compile"), bCompile) && bCompile)
	{
		FStateTreeCompilerLog Log;
		const bool bCompiled = UStateTreeEditingSubsystem::CompileStateTree(Tree, Log);
		Status += bCompiled ? TEXT("\ncompiled") : TEXT("\nNOT compiled");
		for (const TSharedRef<FTokenizedMessage>& Message : Log.ToTokenizedMessages())
		{
			Status += TEXT("\n  ") + Message->ToText().ToString();
		}
	}
	bool bSave = false;
	bool bSaved = false;
	if (Arguments->TryGetBoolField(TEXT("save"), bSave) && bSave)
	{
		bSaved = ClaireonAssetUtils::SaveAsset(Tree, Error);
		Status += bSaved ? TEXT("\nsaved") : *(TEXT("\nNOT saved: ") + Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetBoolField(TEXT("saved"), bSaved);
	return MakeSuccessResult(Data, Status);
}
