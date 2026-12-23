// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonBehaviorTreeTool_ApplyDelta.h"
#include "Tools/ClaireonScriptTransaction.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonBehaviorTreeHelpers.h"
#include "Tools/ClaireonBehaviorTreeScript.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "BehaviorTree/BehaviorTree.h"
#include "ScopedTransaction.h"

FString FClaireonBehaviorTreeTool_ApplyDelta::GetCategory() const { return TEXT("behaviortree"); }
FString FClaireonBehaviorTreeTool_ApplyDelta::GetOperation() const { return TEXT("apply_delta"); }

FString FClaireonBehaviorTreeTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit a Behavior Tree with 'script', short indented text. It is the text behaviortree_get_text shows. The whole script is checked on a copy first, an error changes nothing.");
}

TSharedPtr<FJsonObject> FClaireonBehaviorTreeTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("BehaviorTree asset path"), true);
	S.AddString(TEXT("script"), TEXT("Edits as text, the form behaviortree_get_text shows. Indentation is the tree: "
		"a line under 'Root' or '#id' is a child, a service, a decorator or a value of it. "
		"'BTTask_Wait' makes a node ('BTTask_Wait as name at 0' names it and gives its place), "
		"'#id' under another node moves it there, 'Name = value' sets a property (blackboard keys by name), "
		"'del #id' removes a node with all under it, '# comment'."), true);
	S.AddBoolean(TEXT("save"), TEXT("Save the asset, a read-only file is checked out first."));
	S.AddBoolean(TEXT("dry_run"), TEXT("Only check it."));
	return S.Build();
}

IClaireonTool::FToolResult FClaireonBehaviorTreeTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Script;
	Arguments->TryGetStringField(TEXT("script"), Script);
	FToolResult Result = RunScript(Arguments, Script);
	if (Result.bIsError)
	{
		Result.ErrorMessage = ClaireonTool_ApplyBlueprintDelta::WithCode(Result.ErrorMessage);
	}
	return Result;
}

IClaireonTool::FToolResult FClaireonBehaviorTreeTool_ApplyDelta::RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script)
{
	FString Error;
	FString Path;
	Arguments->TryGetStringField(TEXT("asset_path"), Path);
	UBehaviorTree* Tree = ClaireonBehaviorTreeHelpers::LoadBehaviorTreeAsset(Path, Error);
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

	FClaireonScriptTransaction Transaction({ Tree, Tree->BTGraph });
	FClaireonBehaviorTreeScript Runner(Tree);
	const bool bOk = Runner.Run(Script, Error);
	Runner.Finish();
	if (!bOk)
	{
		return MakeErrorResult(Error + Transaction.RollBack());
	}
	Transaction.End();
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
