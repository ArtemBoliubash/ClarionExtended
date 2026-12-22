// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonPCGTool_ApplyDelta.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonPCGGraphHelpers.h"
#include "Tools/ClaireonPCGScript.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "Tools/FToolSchemaBuilder.h"

#include "PCGGraph.h"
#include "ScopedTransaction.h"

FString FClaireonPCGTool_ApplyDelta::GetCategory() const { return TEXT("pcg"); }
FString FClaireonPCGTool_ApplyDelta::GetOperation() const { return TEXT("apply_delta"); }

FString FClaireonPCGTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit a PCG graph with 'script', short text. It is the text pcg_get_text shows. The whole script is checked on a copy first, an error changes nothing.");
}

TSharedPtr<FJsonObject> FClaireonPCGTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("PCG Graph asset path"), true);
	S.AddString(TEXT("script"), TEXT("Edits as text, the form pcg_get_text shows. 'SurfaceSampler as Points' makes a node, '#Points' edits it, "
		"indented under it 'PointsPerSquaredMeter = 0.2' sets a value and 'In <- #A.Out, #B.Out' makes these the links of a pin ('In <- None' cuts them). "
		"'Output' and 'Input' are the ends of the graph. Not indented, 'Parameters.Density:double = 0.5' adds or sets a graph parameter, "
		"'UserParameterGet' with 'Parameter = Density' reads it. A subgraph node takes 'Subgraph = /Game/Path' and 'Parameters.Name = value'. 'del #Points', '# comment'."), true);
	S.AddBoolean(TEXT("save"), TEXT("Save, a read-only file is checked out first."));
	S.AddBoolean(TEXT("dry_run"), TEXT("Only check it."));
	return S.Build();
}

IClaireonTool::FToolResult FClaireonPCGTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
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

UPCGGraph* FClaireonPCGTool_ApplyDelta::Load(const TSharedPtr<FJsonObject>& Arguments, FString& OutError)
{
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
