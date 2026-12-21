// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonBehaviorTreeTool_ApplyDelta.h"
#include "Tools/FClaireonDeltaApplicator_BehaviorTree.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonBehaviorTreeEditToolBase.h"
#include "Tools/ClaireonBehaviorTreeHelpers.h"
#include "Tools/ClaireonBehaviorTreeScript.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "BehaviorTree/BehaviorTree.h"
#include "ScopedTransaction.h"

FString FClaireonBehaviorTreeTool_ApplyDelta::GetCategory() const { return TEXT("behaviortree"); }
FString FClaireonBehaviorTreeTool_ApplyDelta::GetOperation() const { return TEXT("apply_delta"); }

FString FClaireonBehaviorTreeTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit a Behavior Tree in one call. Best with 'script', short indented text that is checked on a copy first. "
				"Without it: apply an atomic batch of BehaviorTree edits in one transactional call. Execution order: "
				"disconnect -> remove -> create -> connect; any phase failure cancels the transaction so "
				"nothing lands. Counterpart to behaviortree_apply_spec. Pass session_id to edit an already "
				"open behaviortree session (behaviortree_open), or asset_path to open and close a temporary "
				"session for this call.");
}

TSharedPtr<FJsonObject> FClaireonBehaviorTreeTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("session_id"), TEXT("Existing behaviortree edit session id (mutually exclusive with asset_path)."));
	S.AddString(TEXT("asset_path"), TEXT("BehaviorTree asset path; opens a temporary session if no session_id is provided. Fail-on-missing."));
	S.AddString(TEXT("script"), TEXT("Edits as text, the form behaviortree_get_text shows. Indentation is the tree: "
		"a line under 'Root' or '#id' is a child, a service, a decorator or a value of it. "
		"'BTTask_Wait' makes a node ('BTTask_Wait as name at 0' names it and gives its place), "
		"'#id' under another node moves it there, 'Name = value' sets a property (blackboard keys by name), "
		"'del #id' removes a node with all under it, '# comment'."));
	S.AddBoolean(TEXT("save"), TEXT("With script: save the asset, a read-only file is checked out first. Default: false"));
	S.AddBoolean(TEXT("dry_run"), TEXT("With script: only check it. Default: false"));
	S.AddObject(TEXT("disconnect"), TEXT("Phase 1 entries: {parent_id, child_id} detaching child from parent."));
	S.AddObject(TEXT("remove_nodes"), TEXT("Phase 2 entries: node id strings or {id|name} objects."));
	S.AddObject(TEXT("nodes"), TEXT("Phase 3 entries: {id, class, parent_id?|parent_local_id?, properties?}."));
	S.AddObject(TEXT("connections"), TEXT("Phase 4 entries: {parent_id, child_id, child_index?}."));
	return S.Build();
}

IClaireonTool::FToolResult FClaireonBehaviorTreeTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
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
	FClaireonDeltaApplicator_BehaviorTree Applicator;
	return Applicator.ApplyDelta(Arguments, TEXT("[Claireon] Apply BehaviorTree Delta (batch)"));
}

IClaireonTool::FToolResult FClaireonBehaviorTreeTool_ApplyDelta::RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script)
{
	FString Error;
	FString Id;
	UBehaviorTree* Tree = nullptr;
	if (Arguments->TryGetStringField(TEXT("session_id"), Id) && !Id.IsEmpty())
	{
		const FBehaviorTreeEditToolData* Session = ClaireonBehaviorTreeEditToolBase::ToolData.Find(Id);
		Tree = Session ? Session->BehaviorTree.Get() : nullptr;
		Error = FString::Printf(TEXT("session_id '%s' not found"), *Id);
	}
	else
	{
		FString Path;
		Arguments->TryGetStringField(TEXT("asset_path"), Path);
		Tree = ClaireonBehaviorTreeHelpers::LoadBehaviorTreeAsset(Path, Error);
	}
	if (!Tree || !ClaireonBehaviorTreeHelpers::GetBTGraph(Tree, Error))
	{
		return MakeErrorResult(Error);
	}

	{
		// The copy takes the errors, its undo steps are dropped
		FScopedTransaction Check(NSLOCTEXT("Claireon", "CheckTreeScript", "[Claireon] Check Script"));
		const bool bOk = FClaireonBehaviorTreeScript(DuplicateObject<UBehaviorTree>(Tree, GetTransientPackage())).Run(Script, Error);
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

	const FScopedTransaction Transaction(NSLOCTEXT("Claireon", "ApplyTreeScript", "[Claireon] Apply Script"));
	Tree->Modify();
	Tree->BTGraph->Modify();
	FClaireonBehaviorTreeScript Runner(Tree);
	const bool bOk = Runner.Run(Script, Error);
	Runner.Finish();
	if (!bOk)
	{
		return MakeErrorResult(Error);
	}
	FString Status = Runner.Report();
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
