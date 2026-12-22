// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonAnimGraphTools_Session.h"
#include "ClaireonScopedAssetEditor.h"
#include "Tools/ClaireonAnimEditToolBase.h"
#include "Tools/ClaireonAnimGraphHelpers.h"
#include "Tools/ClaireonAssetUtils.h"
#include "ClaireonSessionManager.h"
#include "ClaireonLog.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/AnimBlueprintGeneratedClass.h"
#include "AnimationGraph.h"
#include "ClaireonBlueprintHelpers.h"
#include "EdGraph/EdGraphNode.h"

#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/SavePackage.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

using FToolResult = IClaireonTool::FToolResult;

#define LOCTEXT_NAMESPACE "ClaireonAnimGraphTools_Session"

// ============================================================================
// ClaireonAnimGraphTool_Open
// ============================================================================

FString ClaireonAnimGraphTool_Open::GetOperation() const { return TEXT("open"); }

FString ClaireonAnimGraphTool_Open::GetDescription() const
{
	return TEXT("Open a session-based editing session for an Animation Blueprint. Returns session_id for subsequent operations.");
}

TSharedPtr<FJsonObject> ClaireonAnimGraphTool_Open::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Path to the Animation Blueprint to open"), true);
	S.AddString(TEXT("graph_name"), TEXT("Initial graph to focus on (default: root AnimGraph)"));
	S.AddString(TEXT("response_mode"), TEXT("Response verbosity: 'changed' (default), 'full', or 'status'"));
	S.AddNumber(TEXT("timeout_minutes"), TEXT("Session inactivity timeout in minutes (default: 10; every operation resets the clock)"));
	return S.Build();
}

FToolResult ClaireonAnimGraphTool_Open::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString AssetPath;
	if (!Arguments->TryGetStringField(TEXT("asset_path"), AssetPath))
	{
		return MakeErrorResult(TEXT("Missing required field: asset_path"));
	}

	// Load AnimBP
	FString LoadError;
	UAnimBlueprint* AnimBP = ClaireonAnimGraphHelpers::LoadAnimBlueprint(AssetPath, LoadError);
	if (!IsValid(AnimBP))
	{
		return MakeErrorResult(LoadError);
	}

	// Register delegate
	EnsureDelegateRegistered();

	// Open session
	double TimeoutMinutes = ClaireonDefaultSessionTimeoutMinutes;
	Arguments->TryGetNumberField(TEXT("timeout_minutes"), TimeoutMinutes);
	FMCPOpenSessionResult OpenResult = FClaireonSessionManager::Get().OpenSession(
		AnimBP->GetPathName(), AnimGraphSessionToolName, TimeoutMinutes);

	if (OpenResult.Result == EOpenSessionResult::BlockedByOtherTool)
	{
		const FMCPSession& Blocker = OpenResult.BlockingSession.GetValue();
		const FTimespan Elapsed = FDateTime::UtcNow() - Blocker.LastAccessTime;
		return MakeErrorResult(FString::Printf(
			TEXT("Asset is locked by %s session %s (last activity %dm %ds ago). Close that session first."),
			*Blocker.ToolName, *Blocker.SessionId,
			static_cast<int32>(Elapsed.GetTotalMinutes()),
			static_cast<int32>(Elapsed.GetTotalSeconds()) % 60));
	}

	if (OpenResult.Result == EOpenSessionResult::InvalidAssetPath)
	{
		return MakeErrorResult(FString::Printf(TEXT("Invalid asset path: %s"), *AnimBP->GetPathName()));
	}

	const FString& SessionId = OpenResult.SessionId;

	// Find initial graph (default to root AnimGraph)
	FString GraphName;
	Arguments->TryGetStringField(TEXT("graph_name"), GraphName);

	UEdGraph* InitialGraph = nullptr;
	if (!GraphName.IsEmpty())
	{
		FString GraphError;
		InitialGraph = ClaireonAnimGraphHelpers::FindAnimGraphByName(AnimBP, GraphName, GraphError);
		if (!IsValid(InitialGraph))
		{
			FClaireonSessionManager::Get().CloseSession(SessionId);
			return MakeErrorResult(GraphError);
		}
	}
	else
	{
		// Default to first AnimGraph (uses CollectAllGraphs which traverses parent chain for child BPs)
		TArray<ClaireonAnimGraphHelpers::FAnimGraphInfo> AllGraphs = ClaireonAnimGraphHelpers::CollectAllGraphs(AnimBP);
		for (const auto& Info : AllGraphs)
		{
			if (Info.Type == TEXT("AnimGraph"))
			{
				InitialGraph = Info.Graph;
				break;
			}
		}
	}

	if (!IsValid(InitialGraph))
	{
		FClaireonSessionManager::Get().CloseSession(SessionId);
		return MakeErrorResult(TEXT("No AnimGraph found in this Animation Blueprint"));
	}

	// Create tool data
	FAnimGraphEditToolData NewData;
	NewData.AnimBlueprint = AnimBP;
	NewData.CurrentGraph = InitialGraph;
	NewData.Cursor.GraphName = InitialGraph->GetName();
	NewData.Cursor.ViewportCenter = FVector2D(0.0f, 0.0f);

	// Set response mode
	FString ResponseMode;
	if (Arguments->TryGetStringField(TEXT("response_mode"), ResponseMode))
	{
		NewData.ResponseMode = ResponseMode;
	}
	else
	{
		NewData.ResponseMode = TEXT("full"); // Full on first open
	}

	// Focus cursor on output pose node (if present)
	for (UEdGraphNode* Node : InitialGraph->Nodes)
	{
		if (!IsValid(Node)) continue;
		FString Category = ClaireonAnimGraphHelpers::GetAnimNodeCategory(Node);
		if (Category == TEXT("output_pose"))
		{
			NewData.Cursor.FocusedNodeGuid = Node->NodeGuid;
			break;
		}
	}

	ToolData.Add(SessionId, MoveTemp(NewData));
	FAnimGraphEditToolData* Data = ToolData.Find(SessionId);

	ClaireonAssetEditorWindow::OpenForSession(AnimBP);

	UE_LOG(LogClaireon, Log, TEXT("[AnimGraphEdit] Opened session %s for %s"), *SessionId, *AnimBP->GetPathName());

	Data->Cursor.LastOperationStatus = FString::Printf(TEXT("Opened %s — graph: %s (%d nodes)"),
		*AnimBP->GetName(), *InitialGraph->GetName(), InitialGraph->Nodes.Num());

	return BuildStateResponse(SessionId, Data);
}

// ============================================================================
// ClaireonAnimGraphTool_Close
// ============================================================================

FString ClaireonAnimGraphTool_Close::GetOperation() const { return TEXT("close"); }

FString ClaireonAnimGraphTool_Close::GetDescription() const
{
    return TEXT("Close an animation graph editing session, releasing the asset lock and clearing any in-session state.");
}

TSharedPtr<FJsonObject> ClaireonAnimGraphTool_Close::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("session_id"), TEXT("Session ID to close"), true);
	return S.Build();
}

FToolResult ClaireonAnimGraphTool_Close::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString SessionId;
	FAnimGraphEditToolData* Data = nullptr;
	FToolResult Error;
	if (!RequireSession(Arguments, SessionId, Data, Error)) return Error;

	UAnimBlueprint* AnimBP = Data->AnimBlueprint.Get();

	// No explicit refresh — MarkBlueprintAsModified notifications are sufficient

	ToolData.Remove(SessionId);
	FClaireonSessionManager::Get().CloseSession(SessionId);

	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("status"), TEXT("closed"));
	return MakeSuccessResult(Result, TEXT("Session closed"));
}

// ============================================================================
// ClaireonAnimGraphTool_Save
// ============================================================================

FString ClaireonAnimGraphTool_Save::GetOperation() const { return TEXT("save"); }

FString ClaireonAnimGraphTool_Save::GetDescription() const
{
    return TEXT("Compile and save the Animation Blueprint to disk for the active anim_graph session. Session-mode tool: open via animbp_open first.");
}

TSharedPtr<FJsonObject> ClaireonAnimGraphTool_Save::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("session_id"), TEXT("Session ID"), true);
	return S.Build();
}

FToolResult ClaireonAnimGraphTool_Save::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString SessionId;
	FAnimGraphEditToolData* Data = nullptr;
	FToolResult Error;
	if (!RequireSession(Arguments, SessionId, Data, Error)) return Error;

	UAnimBlueprint* AnimBP = Data->AnimBlueprint.Get();
	if (!IsValid(AnimBP))
	{
		return MakeErrorResult(TEXT("AnimBP no longer valid"));
	}

	// Compile first
	FKismetEditorUtilities::CompileBlueprint(AnimBP, EBlueprintCompileOptions::SkipGarbageCollection);

	// Save — use direct UPackage::SavePackage for AnimBPs (ClaireonAssetUtils::SaveAsset
	// uses the CDO lookup path which fails for newly created AnimBPs)
	UPackage* Package = AnimBP->GetOutermost();
	// The shared resolver already handles both cases -- existing file, or a new package whose
	// filename has to be synthesized -- and picks the extension from the package rather than
	// assuming the asset one.
	FString PackageFileName;
	FString ResolveError;
	if (!ClaireonAssetUtils::ResolvePackageSaveFilename(Package, PackageFileName, ResolveError))
	{
		return MakeErrorResult(ResolveError);
	}

	Package->SetIsExternallyReferenceable(true);
	Package->MarkPackageDirty();

	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	bool bSaveOk = UPackage::SavePackage(Package, AnimBP, *PackageFileName, SaveArgs);
	if (!bSaveOk)
	{
		return MakeErrorResult(FString::Printf(TEXT("Save failed for package: %s"), *Package->GetName()));
	}

	// No explicit refresh — compile already notifies the editor via standard mechanisms

	Data->Cursor.LastOperationStatus = TEXT("Saved");

	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("session_id"), SessionId);
	Result->SetStringField(TEXT("status"), TEXT("saved"));
	return MakeSuccessResult(Result, FString::Printf(TEXT("Saved %s"), *AnimBP->GetPathName()));
}

// ============================================================================
// ClaireonAnimGraphTool_Compile
// ============================================================================

FString ClaireonAnimGraphTool_Compile::GetOperation() const { return TEXT("compile"); }

FString ClaireonAnimGraphTool_Compile::GetDescription() const
{
    return TEXT("Compile the Animation Blueprint of the current session and report any warnings or errors. Session-mode tool: open via animbp_open first.");
}

TSharedPtr<FJsonObject> ClaireonAnimGraphTool_Compile::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("session_id"), TEXT("Session ID"), true);
	return S.Build();
}

FToolResult ClaireonAnimGraphTool_Compile::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString SessionId;
	FAnimGraphEditToolData* Data = nullptr;
	FToolResult Error;
	if (!RequireSession(Arguments, SessionId, Data, Error)) return Error;

	UAnimBlueprint* AnimBP = Data->AnimBlueprint.Get();
	if (!IsValid(AnimBP))
	{
		return MakeErrorResult(TEXT("AnimBP no longer valid"));
	}

	FKismetEditorUtilities::CompileBlueprint(AnimBP);

	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("session_id"), SessionId);
	Result->SetStringField(TEXT("status"), AnimBP->Status == EBlueprintStatus::BS_UpToDate ? TEXT("success") : TEXT("has_issues"));

	// Collect warnings/errors via existing helper
	TSharedPtr<FJsonObject> Warnings = ClaireonAnimGraphHelpers::CollectWarnings(AnimBP);
	if (Warnings)
	{
		Result->SetObjectField(TEXT("warnings"), Warnings);
	}

	Data->Cursor.LastOperationStatus = TEXT("Compiled");
	return MakeSuccessResult(Result, TEXT("Compiled Animation Blueprint"));
}

#undef LOCTEXT_NAMESPACE
