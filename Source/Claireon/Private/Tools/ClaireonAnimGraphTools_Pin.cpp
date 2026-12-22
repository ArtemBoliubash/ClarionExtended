// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonAnimGraphTools_Pin.h"
#include "Tools/ClaireonAnimEditToolBase.h"
#include "Tools/ClaireonAnimGraphEditBase.h"
#include "Tools/ClaireonAnimGraphHelpers.h"
#include "ClaireonBlueprintHelpers.h"
#include "ClaireonLog.h"

#include "Animation/AnimBlueprint.h"
#include "AnimGraphNode_Base.h"
#include "AnimGraphNodeBinding.h"

#include "Kismet2/BlueprintEditorUtils.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "ScopedTransaction.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

using FToolResult = IClaireonTool::FToolResult;

#define LOCTEXT_NAMESPACE "ClaireonAnimGraphTools_Pin"

namespace ClaireonAnimGraphTools_PinInternal
{

// ============================================================================
// Helper: Find UAnimGraphNode_Base by GUID in graph
// ============================================================================

UAnimGraphNode_Base* FindAnimNodeByGuid(UEdGraph* Graph, const FString& GuidStr, FString& OutError)
{
	FGuid ParsedGuid;
	if (!FGuid::Parse(GuidStr, ParsedGuid) || !ParsedGuid.IsValid())
	{
		OutError = FString::Printf(TEXT("Invalid GUID: %s"), *GuidStr);
		return nullptr;
	}

	UEdGraphNode* Node = ClaireonBlueprintHelpers::FindNodeByGuid(Graph, ParsedGuid);
	if (!IsValid(Node))
	{
		OutError = FString::Printf(TEXT("Node not found: %s"), *GuidStr);
		return nullptr;
	}

	UAnimGraphNode_Base* AnimNode = Cast<UAnimGraphNode_Base>(Node);
	if (!IsValid(AnimNode))
	{
		OutError = FString::Printf(TEXT("Node '%s' is not an animation graph node (class: %s)"),
			*Node->GetNodeTitle(ENodeTitleType::ListView).ToString(), *Node->GetClass()->GetName());
		return nullptr;
	}

	return AnimNode;
}

}  // namespace ClaireonAnimGraphTools_PinInternal

// ============================================================================
// ClaireonAnimGraphTool_BindFunction
// ============================================================================

FString ClaireonAnimGraphTool_BindFunction::GetOperation() const { return TEXT("bind_function"); }

FString ClaireonAnimGraphTool_BindFunction::GetDescription() const
{
	return TEXT("Bind a BlueprintThreadSafe function to an anim node event (OnBecomeRelevant, OnUpdate, or "
		"OnInitialUpdate) in the open Animation Blueprint session. Session-mode tool: open via animbp_open first, "
		"then pass session_id, node_guid, event_type, and function_name. The function must already exist on the "
		"AnimBP and be marked BlueprintThreadSafe.");
}

TSharedPtr<FJsonObject> ClaireonAnimGraphTool_BindFunction::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("session_id"), TEXT("Session ID"), true);
	S.AddString(TEXT("node_guid"), TEXT("GUID of the target node"), true);
	S.AddEnum(TEXT("event_type"), TEXT("Event to bind to"),
		{TEXT("OnBecomeRelevant"), TEXT("OnUpdate"), TEXT("OnInitialUpdate")}, true);
	S.AddString(TEXT("function_name"), TEXT("Name of the BlueprintThreadSafe function to bind"), true);
	return S.Build();
}

FToolResult ClaireonAnimGraphTool_BindFunction::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString SessionId;
	FAnimGraphEditToolData* Data = nullptr;
	FToolResult Error;
	if (!RequireSession(Arguments, SessionId, Data, Error)) return Error;

	UAnimBlueprint* AnimBP = Data->AnimBlueprint.Get();
	UEdGraph* Graph = Data->CurrentGraph.Get();

	FString NodeGuidStr, EventType, FunctionName;
	if (!Arguments->TryGetStringField(TEXT("node_guid"), NodeGuidStr))
		return MakeErrorResult(TEXT("Missing required field: node_guid"));
	if (!Arguments->TryGetStringField(TEXT("event_type"), EventType))
		return MakeErrorResult(TEXT("Missing required field: event_type"));
	if (!Arguments->TryGetStringField(TEXT("function_name"), FunctionName))
		return MakeErrorResult(TEXT("Missing required field: function_name"));

	FString FindError;
	UAnimGraphNode_Base* AnimNode = ClaireonAnimGraphTools_PinInternal::FindAnimNodeByGuid(Graph, NodeGuidStr, FindError);
	if (!IsValid(AnimNode)) return MakeErrorResult(FindError);

	FScopedTransaction Transaction(FText::FromString(TEXT("[Claireon] Bind Function to Node")));
	AnimNode->Modify();

	FName FuncFName(*FunctionName);

	if (EventType == TEXT("OnBecomeRelevant"))
	{
		AnimNode->BecomeRelevantFunction.SetSelfMember(FuncFName);
	}
	else if (EventType == TEXT("OnUpdate"))
	{
		AnimNode->UpdateFunction.SetSelfMember(FuncFName);
	}
	else if (EventType == TEXT("OnInitialUpdate"))
	{
		AnimNode->InitialUpdateFunction.SetSelfMember(FuncFName);
	}
	else
	{
		return MakeErrorResult(FString::Printf(TEXT("Invalid event_type: '%s'. Use OnBecomeRelevant, OnUpdate, or OnInitialUpdate"), *EventType));
	}

	FBlueprintEditorUtils::MarkBlueprintAsModified(AnimBP);
	Graph->NotifyGraphChanged();

	Data->LastOperationAffectedNodes.Add(AnimNode->NodeGuid);
	Data->Cursor.LastOperationStatus = FString::Printf(TEXT("Bound '%s' to %s on '%s'"),
		*FunctionName, *EventType,
		*AnimNode->GetNodeTitle(ENodeTitleType::ListView).ToString());

	return BuildStateResponse(SessionId, Data);
}

#undef LOCTEXT_NAMESPACE
