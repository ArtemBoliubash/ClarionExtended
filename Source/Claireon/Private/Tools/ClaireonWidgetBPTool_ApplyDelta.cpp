// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonWidgetBPTool_ApplyDelta.h"
#include "Tools/FClaireonDeltaApplicator_WidgetBP.h"
#include "Tools/FToolSchemaBuilder.h"
#include "Tools/ClaireonAssetUtils.h"
#include "ClaireonPathResolver.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "Tools/ClaireonWidgetBPEditToolBase.h"
#include "Tools/ClaireonWidgetScript.h"
#include "Blueprint/WidgetTree.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "ScopedTransaction.h"
#include "WidgetBlueprint.h"

FString FClaireonWidgetBPTool_ApplyDelta::GetCategory() const { return TEXT("widgetbp"); }
FString FClaireonWidgetBPTool_ApplyDelta::GetOperation() const { return TEXT("apply_delta"); }

FString FClaireonWidgetBPTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit the widget tree of a Widget Blueprint in one call. Best with 'script', short indented text that is checked on a copy first. "
				"Without it: apply an atomic batch of Widget Blueprint edits in one transactional call. Execution order: "
				"remove -> create -> reparent; any phase failure cancels the transaction so nothing lands. No "
				"disconnect phase -- widgets always have exactly one parent. Counterpart to "
				"widgetbp_apply_spec. Pass session_id for an already open widgetbp session (widgetbp_open), "
				"or asset_path for a temporary one.");
}

TSharedPtr<FJsonObject> FClaireonWidgetBPTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("session_id"), TEXT("Existing widgetbp edit session id (mutually exclusive with asset_path)."));
	S.AddString(TEXT("asset_path"), TEXT("Widget Blueprint asset path; opens a temporary session if no session_id is provided. Fail-on-missing."));
	S.AddString(TEXT("script"), TEXT("Edits as text, the form widgetbp_get_text shows. Indentation is the tree: "
		"'TextBlock as Title' under '#Panel' makes a widget there ('at 0' gives its place), 'Text = \"Hi\"' sets a property, "
		"'Slot.Padding = (Left=4)' the placement in the panel, '#Title' under another panel moves it there, 'slot #Name' is a named slot, "
		"'del #Title' removes a widget with all in it, '# comment'. 'Text <- GetTitle' or 'Text <- Stats.Name' binds a property, '<- None' ends it. "
		"'Animation as FadeIn' (not indented) takes the lines of level_sequence_apply_delta: 'Playback = 0..20', 'Possessable as Title', under it 'FloatTrack', "
		"'Property = RenderOpacity', 'Section', 'Keys = 0: 0 | 10: 1'. 'Widget = Title.Slot' or 'self' binds to the slot or the whole widget. 'del Animation #FadeIn'."));
	S.AddBoolean(TEXT("compile"), TEXT("With script: compile and list errors. Default: false"));
	S.AddBoolean(TEXT("save"), TEXT("With script: compile and save, a read-only file is checked out first. Not saved with compile errors. Default: false"));
	S.AddBoolean(TEXT("dry_run"), TEXT("With script: only check it. Default: false"));
	S.AddObject(TEXT("remove_nodes"), TEXT("Phase 2 entries: widget names (strings) or {name|id} objects."));
	S.AddObject(TEXT("nodes"), TEXT("Phase 3 entries: {id, type, parent_id?, name?, slot_properties?{}}. type is widget class (short or path)."));
	S.AddObject(TEXT("connections"), TEXT("Phase 4 entries (reparent, D5): {widget_id, new_parent_id, new_parent_slot_id?}. Delegates to ClaireonWidgetHelpers::MoveWidget."));
	return S.Build();
}

IClaireonTool::FToolResult FClaireonWidgetBPTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Script;
	if (Arguments->TryGetStringField(TEXT("script"), Script))
	{
		FToolResult Result = RunScript(Arguments, Script);
		if (Result.bIsError)
		{
			Result.ErrorMessage = ClaireonTool_ApplyBlueprintDelta::WithCode(Result.ErrorMessage);
		}
		return Result;
	}
	FClaireonDeltaApplicator_WidgetBP Applicator;
	return Applicator.ApplyDelta(Arguments, TEXT("[Claireon] Apply WidgetBP Delta (batch)"));
}

UWidgetBlueprint* FClaireonWidgetBPTool_ApplyDelta::Load(const TSharedPtr<FJsonObject>& Arguments, FString& OutError)
{
	FString Id;
	UWidgetBlueprint* Blueprint = nullptr;
	if (Arguments->TryGetStringField(TEXT("session_id"), Id) && !Id.IsEmpty())
	{
		const FWidgetBPEditToolData* Session = ClaireonWidgetBPEditToolBase::ToolData.Find(Id);
		Blueprint = Session ? Session->WidgetBlueprint.Get() : nullptr;
		OutError = FString::Printf(TEXT("session_id '%s' not found"), *Id);
	}
	else
	{
		FString Path;
		Arguments->TryGetStringField(TEXT("asset_path"), Path);
		const auto Resolved = ClaireonPathResolver::Resolve(Path);
		if (!Resolved.bSuccess)
		{
			OutError = Resolved.Error;
			return nullptr;
		}
		Blueprint = LoadObject<UWidgetBlueprint>(nullptr, *Resolved.ResolvedPath.Path);
		OutError = FString::Printf(TEXT("failed to load Widget Blueprint '%s'"), *Path);
	}
	return Blueprint && Blueprint->WidgetTree ? Blueprint : nullptr;
}

IClaireonTool::FToolResult FClaireonWidgetBPTool_ApplyDelta::RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script)
{
	FString Error;
	UWidgetBlueprint* Blueprint = Load(Arguments, Error);
	if (!Blueprint)
	{
		return MakeErrorResult(Error);
	}
	{
		// The copy takes the errors, its undo steps are dropped
		FScopedTransaction Check(NSLOCTEXT("Claireon", "CheckWidgetScript", "[Claireon] Check Script"));
		const bool bOk = FClaireonWidgetScript(Blueprint, DuplicateObject<UWidgetTree>(Blueprint->WidgetTree, GetTransientPackage())).Run(Script, Error);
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

	FClaireonWidgetScript Runner(Blueprint, Blueprint->WidgetTree);
	bool bOk = false;
	{
		const FScopedTransaction Transaction(NSLOCTEXT("Claireon", "ApplyWidgetScript", "[Claireon] Apply Script"));
		Blueprint->Modify();
		Blueprint->WidgetTree->SetFlags(RF_Transactional);
		Blueprint->WidgetTree->Modify();
		bOk = Runner.Run(Script, Error);
		if (Runner.ChangedTree())
		{
			FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
		}
		else
		{
			FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
		}
	}
	if (!bOk)
	{
		return MakeErrorResult(Error);
	}

	FString Status = Runner.Report();
	bool bCompile = false;
	bool bSave = false;
	bool bSaved = false;
	Arguments->TryGetBoolField(TEXT("compile"), bCompile);
	Arguments->TryGetBoolField(TEXT("save"), bSave);
	if (bCompile || bSave)
	{
		FCompilerResultsLog Log;
		FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipSave, &Log);
		Status += FString::Printf(TEXT("\ncompiled: %d error(s), %d warning(s)"), Log.NumErrors, Log.NumWarnings);
		int32 Shown = 0;
		for (const TSharedRef<FTokenizedMessage>& Message : Log.Messages)
		{
			if (Message->GetSeverity() <= EMessageSeverity::Warning && Shown++ < 10)
			{
				Status += TEXT("\n  ") + Message->ToText().ToString();
			}
		}
		Error = TEXT("the Blueprint does not compile");
		bSaved = bSave && Log.NumErrors == 0 && ClaireonAssetUtils::SaveAsset(Blueprint, Error);
	}
	if (bSave)
	{
		Status += bSaved ? TEXT("\nsaved") : *(TEXT("\nNOT saved: ") + Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetBoolField(TEXT("saved"), bSaved);
	return MakeSuccessResult(Data, Status);
}
