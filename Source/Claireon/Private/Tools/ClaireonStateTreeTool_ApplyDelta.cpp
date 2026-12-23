// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonStateTreeTool_ApplyDelta.h"
#include "Tools/ClaireonScriptTransaction.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Tools/ClaireonAssetUtils.h"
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
	return TEXT("Edit a State Tree with 'script', short indented text. It is the text statetree_get_text shows. The whole script is checked on a copy first, an error changes nothing.");
}

TSharedPtr<FJsonObject> FClaireonStateTreeTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("StateTree asset path"), true);
	S.AddString(TEXT("script"), TEXT("Edits as text, the form statetree_get_text shows, indentation is the tree. 'State as Idle' makes a state, '#Idle' edits it, "
		"under it nodes by class ('StateTreeDelayTask as Wait'), 'Transition' and more states. 'Name = value' sets a value, a transition goes to 'State = #Idle' or 'State = Succeeded', "
		"'Duration <- #Wait.Duration' binds a property ('Duration <- None' cuts it), 'Duration <- AddFloat(Left=#Wait.Duration, Right=2)' through a property function, 'Speed -> Parameters.Speed' sends an output, 'Parameters.Speed:float = 3' makes a parameter. Not indented: global tasks, evaluators, "
		"parameters and 'Schema.X = value'. '#id at 0' moves, 'del #id' removes, '# comment'."), true);
	S.AddBoolean(TEXT("compile"), TEXT("Compile and list messages."));
	S.AddBoolean(TEXT("save"), TEXT("Save, a read-only file is checked out first."));
	S.AddBoolean(TEXT("dry_run"), TEXT("Only check it."));
	return S.Build();
}

IClaireonTool::FToolResult FClaireonStateTreeTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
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

IClaireonTool::FToolResult FClaireonStateTreeTool_ApplyDelta::RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script)
{
	FString Error;
	FString Path;
	Arguments->TryGetStringField(TEXT("asset_path"), Path);
	UStateTree* Tree = ClaireonStateTreeHelpers::LoadStateTreeAsset(Path, Error);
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
		FClaireonScriptTransaction Transaction({ Tree });
		const bool bOk = Runner.Run(Script, Error);
		Runner.Finish();
		if (!bOk)
		{
			return MakeErrorResult(Error + Transaction.RollBack());
		}
	}
	FString Status = Runner.Report();
	bool bCompile = false;
	bool bSave = false;
	Arguments->TryGetBoolField(TEXT("compile"), bCompile);
	Arguments->TryGetBoolField(TEXT("save"), bSave);
	bool bCompiled = false;
	if (bCompile || bSave)
	{
		FStateTreeCompilerLog Log;
		bCompiled = UStateTreeEditingSubsystem::CompileStateTree(Tree, Log);
		Status += bCompiled ? TEXT("\ncompiled") : TEXT("\nNOT compiled");
		for (const TSharedRef<FTokenizedMessage>& Message : Log.ToTokenizedMessages())
		{
			Status += TEXT("\n  ") + Message->ToText().ToString();
		}
	}
	bool bSaved = false;
	if (bSave)
	{
		Error = TEXT("it does not compile");
		bSaved = bCompiled && ClaireonAssetUtils::SaveAsset(Tree, Error);
		Status += bSaved ? TEXT("\nsaved") : *(TEXT("\nNOT saved: ") + Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetBoolField(TEXT("saved"), bSaved);
	return MakeSuccessResult(Data, Status);
}
