// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonPCGTool_ApplyDelta.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonPCGGraphEditToolBase.h"
#include "Tools/ClaireonPCGGraphHelpers.h"
#include "Tools/ClaireonPCGScript.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "Tools/FClaireonDeltaApplicator_PCGGraph.h"
#include "Tools/FToolSchemaBuilder.h"

#include "PCGGraph.h"
#include "ScopedTransaction.h"

FString FClaireonPCGTool_ApplyDelta::GetCategory() const { return TEXT("pcg"); }
FString FClaireonPCGTool_ApplyDelta::GetOperation() const { return TEXT("apply_delta"); }

FString FClaireonPCGTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit a PCG graph in one call. Best with 'script', short text that is checked on a copy first. "
				"Without it: apply an atomic batch of edits in one transactional call. Execution order: "
				"disconnect -> remove -> create -> connect; any phase failure cancels the transaction so "
				"nothing lands. Pin names are exact-match, with no fuzzy resolution. Counterpart to "
				"pcg_apply_spec. Pass session_id for an already open pcg session (pcg_open), or asset_path "
				"for a temporary one.");
}

TSharedPtr<FJsonObject> FClaireonPCGTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("session_id"), TEXT("Existing pcg edit session id (mutually exclusive with asset_path)."));
	S.AddString(TEXT("asset_path"), TEXT("PCG Graph asset path; opens a temporary session if no session_id is provided. Fail-on-missing."));
	S.AddString(TEXT("script"), TEXT("Edits as text, the form pcg_get_text shows. 'SurfaceSampler as Points' makes a node, '#Points' edits it, "
		"indented under it 'PointsPerSquaredMeter = 0.2' sets a value and 'In <- #A.Out, #B.Out' makes these the links of a pin ('In <- None' cuts them). "
		"'Output' and 'Input' are the ends of the graph. Not indented, 'Parameters.Density:double = 0.5' adds or sets a graph parameter, "
		"'UserParameterGet' with 'Parameter = Density' reads it. A subgraph node takes 'Subgraph = /Game/Path' and 'Parameters.Name = value'. 'del #Points', '# comment'."));
	S.AddBoolean(TEXT("save"), TEXT("With script: save, a read-only file is checked out first. Default: false"));
	S.AddBoolean(TEXT("dry_run"), TEXT("With script: only check it. Default: false"));
	S.AddObject(TEXT("disconnect"), TEXT("Phase 1 entries: {source_node, source_pin, target_node, target_pin} (exact-match pin names)."));
	S.AddObject(TEXT("remove_nodes"), TEXT("Phase 2 entries: node id strings or {id|name} objects."));
	S.AddObject(TEXT("nodes"), TEXT("Phase 3 entries: {id, type, properties?}."));
	S.AddObject(TEXT("connections"), TEXT("Phase 4 entries: {source_node, source_pin, target_node, target_pin} (exact-match)."));
	return S.Build();
}

IClaireonTool::FToolResult FClaireonPCGTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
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
	FClaireonDeltaApplicator_PCGGraph Applicator;
	return Applicator.ApplyDelta(Arguments, TEXT("[Claireon] Apply PCG Delta (batch)"));
}

UPCGGraph* FClaireonPCGTool_ApplyDelta::Load(const TSharedPtr<FJsonObject>& Arguments, FString& OutError)
{
	FString Id;
	if (Arguments->TryGetStringField(TEXT("session_id"), Id) && !Id.IsEmpty())
	{
		const FPCGGraphEditToolData* Session = ClaireonPCGGraphEditToolBase::ToolData.Find(Id);
		OutError = FString::Printf(TEXT("session_id '%s' not found"), *Id);
		return Session ? Session->PCGGraph.Get() : nullptr;
	}
	FString Path;
	Arguments->TryGetStringField(TEXT("asset_path"), Path);
	return ClaireonPCGGraphHelpers::LoadPCGGraphAsset(Path, OutError);
}

IClaireonTool::FToolResult FClaireonPCGTool_ApplyDelta::RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script)
{
	FString Error;
	UPCGGraph* Graph = Load(Arguments, Error);
	if (!Graph)
	{
		return MakeErrorResult(Error);
	}
	{
		// The copy takes the errors, its undo steps are dropped
		FScopedTransaction Check(NSLOCTEXT("Claireon", "CheckPCGScript", "[Claireon] Check Script"));
		const bool bOk = FClaireonPCGScript(FClaireonPCGScript::MakeCopy(Graph), Graph).Run(Script, Error);
		Check.Cancel();
		if (!bOk)
		{
			return MakeErrorResult(Error + TEXT(" (nothing was changed)"));
		}
	}
	bool bFlag = false;
	if (Arguments->TryGetBoolField(TEXT("dry_run"), bFlag) && bFlag)
	{
		return MakeSuccessResult(MakeShared<FJsonObject>(), TEXT("dry run ok"));
	}

	FClaireonPCGScript Runner(Graph);
	{
		const FScopedTransaction Transaction(NSLOCTEXT("Claireon", "ApplyPCGScript", "[Claireon] Apply Script"));
		Graph->SetFlags(RF_Transactional);
		Graph->Modify();
		const bool bOk = Runner.Run(Script, Error);
		Runner.PlaceNew();
		ClaireonPCGGraphHelpers::NotifyGraphChanged(Graph, ClaireonPCGGraphHelpers::EPCGGraphEditOp::Batch);
		if (!bOk)
		{
			return MakeErrorResult(Error);
		}
	}
	Graph->MarkPackageDirty();
	FString Status = Runner.Report();
	const bool bSaved = Arguments->TryGetBoolField(TEXT("save"), bFlag) && bFlag && ClaireonAssetUtils::SaveAsset(Graph, Error);
	if (bFlag)
	{
		Status += bSaved ? TEXT("\nsaved") : *(TEXT("\nNOT saved: ") + Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetBoolField(TEXT("saved"), bSaved);
	return MakeSuccessResult(Data, Status);
}
