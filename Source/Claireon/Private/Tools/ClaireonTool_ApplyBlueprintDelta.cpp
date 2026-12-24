// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "Tools/ClaireonPropertyResolver.h"
#include "Tools/ClaireonPropertyText.h"
#include "Tools/ClaireonAnimNodeText.h"
#include "AnimGraphNode_Base.h"
#include "Tools/ClaireonBlueprintGraphEditToolBase.h"
#include "Tools/ClaireonAnimEditToolBase.h" // FToolSchemaBuilder
#include "ClaireonBlueprintNodeFactory.h"
#include "Tools/ClaireonBlueprintGraphTool_AddFunction.h"
#include "Tools/ClaireonGraphExpression.h"
#include "Tools/ClaireonScriptBlocks.h"
#include "Tools/ClaireonTool_GetBlueprintGraph.h"
#include "Tools/ClaireonBlueprintGraphEditToolBase_Internal.h"
#include "ClaireonBlueprintHelpers.h"
#include "ClaireonLog.h"
#include "ClaireonNameResolver.h"

#include "Algo/StableSort.h"
#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "GameplayTagContainer.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_EnumEquality.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_Knot.h"
#include "EdGraphNode_Comment.h"

#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/CompilerResultsLog.h"
#include "EdGraphToken.h"
#include "ScopedTransaction.h"
#include "Editor.h"
#include "Editor/Transactor.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/ScopeExit.h"

using FToolResult = IClaireonTool::FToolResult;

#define LOCTEXT_NAMESPACE "ClaireonTool_ApplyBlueprintDelta"

// ============================================================================
// Helpers — mirror the anim batch tool's node/pin resolution helpers
// ============================================================================

namespace ClaireonTool_ApplyBlueprintDelta_Private
{
	// File-local discriminator prefix (BPApplyDelta_) on every anon-namespace
	// helper: anon namespaces are not isolation under unity batching, and
	// ResolveNodeRef/FindPinOnNode also exist in ClaireonAnimGraphTools_Batch.cpp.

	// True if Ref is a plausible GUID prefix: after stripping hyphens it is
	// 8..32 hex characters. Output is the uppercased hyphen-free hex prefix,
	// comparable against FGuid::ToString(EGuidFormats::Digits).
	bool BPApplyDelta_TryNormalizeGuidPrefix(const FString& Ref, FString& OutHexPrefix)
	{
		FString Stripped = Ref.Replace(TEXT("-"), TEXT(""));
		if (Stripped.Len() < 8 || Stripped.Len() > 32)
		{
			return false;
		}
		for (int32 I = 0; I < Stripped.Len(); ++I)
		{
			if (!FChar::IsHexDigit(Stripped[I]))
			{
				return false;
			}
		}
		OutHexPrefix = Stripped.ToUpper();
		return true;
	}

	UEdGraphNode* BPApplyDelta_ResolveNodeRef(
		const FString& Ref,
		const TMap<FString, UEdGraphNode*>& LocalIdMap,
		UEdGraph* Graph,
		FString& OutError)
	{
		if (Ref.IsEmpty())
		{
			OutError = TEXT("Empty node reference");
			return nullptr;
		}

		if (UEdGraphNode* const* Found = LocalIdMap.Find(Ref))
		{
			return *Found;
		}
		// The ends of a function, statement blocks start and return there
		if (Ref == TEXT("@entry") || Ref == TEXT("@result"))
		{
			const UClass* Wanted = Ref == TEXT("@entry") ? UK2Node_FunctionEntry::StaticClass() : UK2Node_FunctionResult::StaticClass();
			for (UEdGraphNode* Node : Graph->Nodes)
			{
				if (IsValid(Node) && Node->IsA(Wanted))
				{
					return Node;
				}
			}
			OutError = FString::Printf(TEXT("graph '%s' has no function %s"), *Graph->GetName(), Ref == TEXT("@entry") ? TEXT("entry, use 'event Name:' here") : TEXT("result to return a value"));
			return nullptr;
		}

		FGuid ParsedGuid;
		if (FGuid::Parse(Ref, ParsedGuid) && ParsedGuid.IsValid())
		{
			if (UEdGraphNode* Node = ClaireonBlueprintHelpers::FindNodeByGuid(Graph, ParsedGuid); IsValid(Node))
			{
				return Node;
			}
		}

		// GUID prefix: >= 8 hex chars (hyphens ignored) matching exactly one
		// node's GUID. Ambiguity is a hard error naming every candidate; zero
		// matches fall through to title matching (a hex-looking title is legal).
		FString HexPrefix;
		if (BPApplyDelta_TryNormalizeGuidPrefix(Ref, HexPrefix))
		{
			TArray<UEdGraphNode*> PrefixMatches;
			for (UEdGraphNode* Node : Graph->Nodes)
			{
				if (IsValid(Node) && Node->NodeGuid.ToString(EGuidFormats::Digits).StartsWith(HexPrefix, ESearchCase::IgnoreCase))
				{
					PrefixMatches.Add(Node);
				}
			}
			if (PrefixMatches.Num() == 1)
			{
				return PrefixMatches[0];
			}
			if (PrefixMatches.Num() > 1)
			{
				// Shares the formatter with the title path and with ResolveNodeGuidString:
				// one ambiguity sentence, and candidates carry titles rather than bare GUIDs.
				OutError = ClaireonBlueprintHelpers::FormatAmbiguousNodeMatch(
					Graph, TEXT("GUID prefix"), Ref, PrefixMatches,
					TEXT("Provide more characters or the full GUID."));
				return nullptr;
			}
		}

		TArray<UEdGraphNode*> Matches = ClaireonBlueprintHelpers::FindNodesByTitle(Graph, Ref);
		if (Matches.Num() == 1) return Matches[0];
		if (Matches.Num() > 1)
		{
			OutError = ClaireonBlueprintHelpers::FormatTitleMatchFailure(
				Graph, Ref, Matches, TEXT("a GUID or local ID"));
			return nullptr;
		}

		// Keep the local-ID/GUID-prefix context in the sentence -- the generic title-only
		// message would lose it -- and append the title suggestions when there are any.
		const FString Suggestions = ClaireonBlueprintHelpers::FormatTitleSuggestions(
			Graph, Ref, TEXT("a GUID or local ID"));
		OutError = FString::Printf(
			TEXT("Node reference '%s' not found (checked local IDs, GUID, GUID prefix, title)."), *Ref);
		if (!Suggestions.IsEmpty())
		{
			OutError += TEXT(" ") + Suggestions;
		}
		return nullptr;
	}

	UEdGraphPin* BPApplyDelta_FindPinOnNode(UEdGraphNode* Node, const FString& PinName, FString& OutError)
	{
		// #out is the value a node gives, #0 its first data input
		if (PinName.StartsWith(TEXT("#")))
		{
			const bool bOut = PinName == TEXT("#out");
			UEdGraphPin* Return = bOut ? Node->FindPin(UEdGraphSchema_K2::PN_ReturnValue, EGPD_Output) : nullptr;
			if (Return)
			{
				return Return;
			}
			int32 Left = bOut ? 0 : FCString::Atoi(*PinName + 1);
			for (UEdGraphPin* Pin : Node->Pins)
			{
				const bool bData = Pin && !Pin->bHidden && Pin->Direction == (bOut ? EGPD_Output : EGPD_Input)
					&& Pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Exec && Pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Delegate
					&& (bOut || Pin->PinName != UEdGraphSchema_K2::PN_Self);
				if (bData && Left-- == 0)
				{
					return Pin;
				}
			}
			OutError = bOut ? FString::Printf(TEXT("'%s' gives no value"), *Node->GetNodeTitle(ENodeTitleType::ListView).ToString())
				: FString::Printf(TEXT("'%s' has no input number %d"), *Node->GetNodeTitle(ENodeTitleType::ListView).ToString(), FCString::Atoi(*PinName + 1) + 1);
			return nullptr;
		}
		for (UEdGraphPin* Pin : Node->Pins)
		{
			if (Pin && Pin->PinName.ToString().Equals(PinName, ESearchCase::IgnoreCase))
			{
				return Pin;
			}
		}

		// The name shown on the node, spaces ignored, as in "True" or "In String"
		const FString Wanted = PinName.Replace(TEXT(" "), TEXT(""));
		for (UEdGraphPin* Pin : Node->Pins)
		{
			if (Pin && !Pin->bHidden && (Node->GetPinDisplayName(Pin).ToString().Replace(TEXT(" "), TEXT("")).Equals(Wanted, ESearchCase::IgnoreCase)
				|| Pin->PinName.ToString().Replace(TEXT(" "), TEXT("")).Equals(Wanted, ESearchCase::IgnoreCase)))
			{
				return Pin;
			}
		}

		// The default exec names fall back to the first exec pin on that side, as Exec and LoopBody of a macro,
		// then to the only visible pin on that side, as on a variable get
		const bool bDefaultOut = PinName.Equals(TEXT("then"), ESearchCase::IgnoreCase);
		const bool bDefaultIn = PinName.Equals(TEXT("execute"), ESearchCase::IgnoreCase);
		if (bDefaultOut || bDefaultIn)
		{
			UEdGraphPin* FirstExec = nullptr;
			UEdGraphPin* Only = nullptr;
			int32 Count = 0;
			for (UEdGraphPin* Pin : Node->Pins)
			{
				if (!Pin || Pin->bHidden || Pin->Direction != (bDefaultOut ? EGPD_Output : EGPD_Input))
				{
					continue;
				}
				Only = Pin;
				++Count;
				if (!FirstExec && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec)
				{
					FirstExec = Pin;
				}
			}
			if (FirstExec)
			{
				return FirstExec;
			}
			if (Count == 1)
			{
				return Only;
			}
		}

		TArray<FString> PinNames;
		for (UEdGraphPin* Pin : Node->Pins)
		{
			if (Pin)
			{
				PinNames.Add(FString::Printf(TEXT("%s (%s)"),
					*Pin->PinName.ToString(),
					Pin->Direction == EGPD_Input ? TEXT("in") : TEXT("out")));
			}
		}
		OutError = FString::Printf(TEXT("Pin '%s' not found on '%s'. Available: %s"),
			*PinName,
			*Node->GetNodeTitle(ENodeTitleType::ListView).ToString(),
			*FString::Join(PinNames, TEXT(", ")));
		return nullptr;
	}
}
using namespace ClaireonTool_ApplyBlueprintDelta_Private;

// ============================================================================
// ClaireonTool_ApplyBlueprintDelta
// ============================================================================

FString ClaireonTool_ApplyBlueprintDelta::GetOperation() const { return TEXT("apply_delta"); }

FString ClaireonTool_ApplyBlueprintDelta::GetDescription() const
{
	return TEXT("Edit Blueprint graphs, variables and functions with 'script', short text. An error takes everything back. "
		"Returns id_map of local id -> GUID.");
}

TSharedPtr<FJsonObject> ClaireonTool_ApplyBlueprintDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("session_id"), TEXT("Session ID from a prior bp_open or bp_create call (or pass asset_path to auto-open)"), false);
	S.AddString(TEXT("asset_path"), TEXT("Blueprint asset path (alternative to session_id; auto-opens a session)"), false);
	S.AddString(TEXT("graph_name"), TEXT("Graph to edit. Omit for the session cursor graph."), false);
	S.AddString(TEXT("response_mode"), TEXT("Default answers with status and id_map, 'changed' adds the touched nodes as bp_get_graph text in data.changed (a dry run adds it unless 'status')."), false);
	S.AddBoolean(TEXT("compile"), TEXT("Compile the Blueprint after a successful edit and list up to 10 errors and warnings under 'compile'."));
	S.AddBoolean(TEXT("save"), TEXT("Compile and save after a successful edit. A read-only file is checked out first, the answer names the user who holds it if that fails. Not saved with compile errors."));
	S.AddString(TEXT("revision"), TEXT("The 'revision' of the graph as bp_get_graph or the last edit gave it. The edit is refused when the graph changed since."), false);
	S.AddBoolean(TEXT("dry_run"), TEXT("Run and check every step, report it with the changed text, then take it all back. The Blueprint stays as it was."));
	S.AddString(TEXT("script"), TEXT("Edits as text, one per line, '#' starts a comment. Node refs: local id, GUID (prefix) or \"Quoted Title\"; pins by name or shown name, quote ones with spaces.\n"
		"p = KismetSystemLibrary.PrintString   (also: g = get Var or get Var@Class, s = set Var, u = parent Func, f = SelfFunc, d = Delay, e = event ReceiveBeginPlay, h = event TakeHit in=Amount:float, o = event Box.OnComponentBeginOverlap, t = Timeline timeline_name=Fade length=1, b = Branch, c = Cast target_class=X, y = K2Node_GetSubsystem subsystem_class=X, extra key=value or @x,y)\n"
		"p.InString = Hello   (pin default, rest of line)\n"
		"\"Event BeginPlay\" -> b -> p   (exec chain, bare nodes use then/execute, a middle pin is the output it leaves by: b.else)\n"
		"g -> p.\"In String\"   (data, a bare source with one output uses it)\n"
		"br.Condition <- Health <= 0 and not Dead   (expression: + - * / % compare and or not, Func(a, Pin=b), Class.Func(), obj.Var, obj.Func(), Cast(Class, obj))\n"
		"event TakeHit(Amount: float):   (or event Box.OnComponentHit(OtherActor):, statement block, indented lines below; 'after node:' or 'after node.pin:' puts lines into an old chain, what ran next runs after them, 'body:' fills the function graph_name)\n"
		"    Health = Health - Amount   (also: Func(x), let x = Func(), obj.Var = v, X += 1, node_id)\n"
		"    if Health <= 0:   (elif, else, while cond:, for item in Items:, for i in 0 to 5:, break, return value)\n"
		"        PrintString(\"dead\")\n"
		"cut node.pin [other_node]   del node1 node2\n"
		"var Health float default_value=100   delvar Old1 Old2   (before the nodes, removals last)\n"
		"default Health = 50   default Mesh.CastShadow = false   default Tags += Enemy   (value of the class or one of its components, inherited ones too)\n"
		"asset /Game/A /Game/B [graph=Name]   (the lines below edit these Blueprints, up to the next asset line. All are checked before the first is changed)\n"
		"func Heal in=Amount:float out=Ok:bool is_pure=true   (made first, graph_name may name it to fill it in the same call)\n"
		"comment \"Text\" node1 node2   (box around the nodes after layout)\n"
		"bp_get_graph text pastes back as is: a node line (id first, or id = Type) picks the node, its indented lines edit it: pin = value, pin <- src.pin, pin -> dst. A new link, value or expression replaces what the pin had, pure nodes only it read go away. Node lines of another graph are made here, so graph text can be copied."), false);
	S.AddBoolean(TEXT("prefer_local_gets"), TEXT("Default true. When a connection sources a function parameter from the entry node, or a variable read more than 512 units from the consumer, emit a get next to the consumer instead of a long wire. Set false for literal wiring, e.g. when deliberately sharing one source pin."));
	S.AddBoolean(TEXT("auto_layout"), TEXT("Default true. After wiring, the nodes this call created or rewired are arranged in place with the Epic layered layout, overriding 'position', so no bp_format is needed. A node wired to nothing keeps its 'position'. Existing nodes covered by the new ones shift right. Set false to keep every 'position' as given."));
	return S.Build();
}

FToolResult ClaireonTool_ApplyBlueprintDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Script;
	if (!Arguments->TryGetStringField(TEXT("script"), Script))
	{
		const TSharedPtr<FJsonObject>* Nested = nullptr;
		if (Arguments->TryGetObjectField(TEXT("params"), Nested))
		{
			(*Nested)->TryGetStringField(TEXT("script"), Script);
		}
	}
	TArray<FString> Lines;
	Script.ParseIntoArrayLines(Lines);
	const bool bManyAssets = Lines.ContainsByPredicate([](const FString& Line)
	{
		return Line.TrimStart().StartsWith(TEXT("asset /"));
	});
	FToolResult Result = bManyAssets ? ApplyMany(Arguments, Script) : ApplyOne(Arguments);
	if (Result.bIsError)
	{
		Result.ErrorMessage = WithCode(Result.ErrorMessage);
	}
	return Result;
}

FString ClaireonTool_ApplyBlueprintDelta::WithCode(const FString& Message)
{
	// The error of a script inside another one has its code
	if (Message.StartsWith(TEXT("[")))
	{
		return Message;
	}
	// Quoted names say nothing about the kind of the error
	FString Plain;
	bool bQuoted = false;
	for (const TCHAR C : Message)
	{
		bQuoted = C == TEXT('\'') ? !bQuoted : bQuoted;
		if (!bQuoted)
		{
			Plain.AppendChar(FChar::ToLower(C));
		}
	}
	// The first phrase found wins
	static const TPair<const TCHAR*, const TCHAR*> Codes[] = {
		{ TEXT("changed since revision"), TEXT("stale-graph") },
		{ TEXT("asset is locked by"), TEXT("asset-locked") },
		{ TEXT("ambiguous"), TEXT("ambiguous-node") },
		{ TEXT("cannot connect"), TEXT("bad-link") },
		{ TEXT("trycreateconnection"), TEXT("bad-link") },
		{ TEXT("node reference"), TEXT("unknown-node") },
		{ TEXT("node not found"), TEXT("unknown-node") },
		{ TEXT("pin ' not found"), TEXT("unknown-pin") },
		{ TEXT("gives no value"), TEXT("unknown-pin") },
		{ TEXT("has no input number"), TEXT("unknown-pin") },
		{ TEXT("function ' not found"), TEXT("unknown-function") },
		{ TEXT("did not bind"), TEXT("unknown-function") },
		{ TEXT("no variable '"), TEXT("unknown-variable") },
		{ TEXT("graph ' not found"), TEXT("unknown-graph") },
		{ TEXT("no graph named"), TEXT("unknown-graph") },
		{ TEXT("property"), TEXT("bad-default") },
		{ TEXT("node type"), TEXT("unknown-node-type") },
		{ TEXT("node_type"), TEXT("unknown-node-type") },
		{ TEXT("class"), TEXT("unknown-class") },
		{ TEXT("failed to load"), TEXT("unknown-asset") },
		{ TEXT("default"), TEXT("bad-value") },
		{ TEXT("value"), TEXT("bad-value") },
		{ TEXT("script line"), TEXT("syntax") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Entry : Codes)
	{
		if (Plain.Contains(Entry.Key, ESearchCase::CaseSensitive))
		{
			return FString::Printf(TEXT("[%s] %s"), Entry.Value, *Message);
		}
	}
	return TEXT("[failed] ") + Message;
}

FToolResult ClaireonTool_ApplyBlueprintDelta::ApplyMany(const TSharedPtr<FJsonObject>& Arguments, const FString& Script)
{
	struct FPart
	{
		TArray<FString> Assets;
		FString Graph;
		FString Script;
		bool bEmpty = true;
	};
	TArray<FPart> Parts;
	FPart& First = Parts.AddDefaulted_GetRef();
	FString OwnAsset;
	if (Arguments->TryGetStringField(TEXT("asset_path"), OwnAsset))
	{
		First.Assets.Add(OwnAsset);
	}
	Arguments->TryGetStringField(TEXT("graph_name"), First.Graph);
	TArray<FString> Lines;
	Script.ParseIntoArrayLines(Lines, false);
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		if (Lines[Index].TrimStart().StartsWith(TEXT("asset /")))
		{
			FPart& Part = Parts.AddDefaulted_GetRef();
			// Blank lines keep the line numbers of errors right
			Part.Script = FString::ChrN(Index + 1, TEXT('\n'));
			TArray<FString> Words = Tokenize(Lines[Index].Replace(TEXT(","), TEXT(" ")).TrimStartAndEnd());
			for (int32 Word = 1; Word < Words.Num() && !Words[Word].StartsWith(TEXT("#")); ++Word)
			{
				if (!Words[Word].StartsWith(TEXT("graph=")))
				{
					Part.Assets.AddUnique(Words[Word]);
				}
				else
				{
					Part.Graph = Unquote(Words[Word].Mid(6));
				}
			}
			continue;
		}
		FPart& Part = Parts.Last();
		Part.Script += Lines[Index] + TEXT("\n");
		const FString Text = Lines[Index].TrimStart();
		Part.bEmpty = Part.bEmpty && (Text.IsEmpty() || Text.StartsWith(TEXT("#")));
	}
	Parts.RemoveAll([](const FPart& Part) { return Part.bEmpty; });

	const auto ArgumentsFor = [&Arguments](const FPart& Part, const FString& Asset)
	{
		TSharedPtr<FJsonObject> One = MakeShared<FJsonObject>(*Arguments);
		One->RemoveField(TEXT("session_id"));
		One->RemoveField(TEXT("graph_name"));
		One->RemoveField(TEXT("revision"));
		One->SetStringField(TEXT("asset_path"), Asset);
		One->SetStringField(TEXT("script"), Part.Script);
		if (!Part.Graph.IsEmpty())
		{
			One->SetStringField(TEXT("graph_name"), Part.Graph);
		}
		return One;
	};
	// A second part of the same asset may need what the first one makes, only the first is checked ahead
	TSet<FString> Checked;
	for (const FPart& Part : Parts)
	{
		if (Part.Assets.IsEmpty())
		{
			return MakeErrorResult(TEXT("The lines above the first 'asset /Game/...' line need asset_path"));
		}
		for (const FString& Asset : Part.Assets)
		{
			bool bSeen = false;
			Checked.Add(Asset, &bSeen);
			if (bSeen)
			{
				continue;
			}
			const TSharedPtr<FJsonObject> Check = ArgumentsFor(Part, Asset);
			Check->SetBoolField(TEXT("dry_run"), true);
			Check->SetStringField(TEXT("response_mode"), TEXT("status"));
			FToolResult Result = ApplyOne(Check);
			if (Result.bIsError)
			{
				Result.ErrorMessage = FString::Printf(TEXT("%s: %s (no asset was changed)"), *Asset, *Result.ErrorMessage);
				return Result;
			}
		}
	}

	FToolResult Total;
	Total.Data = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Reports;
	TArray<FString> Done;
	for (const FPart& Part : Parts)
	{
		for (const FString& Asset : Part.Assets)
		{
			FToolResult Result = ApplyOne(ArgumentsFor(Part, Asset));
			if (Result.bIsError)
			{
				Result.ErrorMessage = FString::Printf(TEXT("%s: %s (changed already: %s)"), *Asset, *Result.ErrorMessage,
					Done.IsEmpty() ? TEXT("none") : *FString::Join(Done, TEXT(", ")));
				return Result;
			}
			Done.Add(Asset);
			Reports.Add(MakeShared<FJsonValueObject>(Result.Data));
			Total.Summary += FString::Printf(TEXT("%s%s: %s"), Total.Summary.IsEmpty() ? TEXT("") : TEXT("\n"), *Asset, *Result.Summary);
			for (const FString& Warning : Result.Warnings)
			{
				Total.Warnings.Add(Asset + TEXT(": ") + Warning);
			}
		}
	}
	Total.Data->SetArrayField(TEXT("assets"), Reports);
	return Total;
}

FToolResult ClaireonTool_ApplyBlueprintDelta::ApplyOne(const TSharedPtr<FJsonObject>& Arguments)
{
	TSharedPtr<FJsonObject> Params;
	FString SessionId;
	FBlueprintEditToolData* Data = nullptr;
	FToolResult SessionError;
	// A graph the script itself adds with 'func' does not exist yet when the session opens
	TSharedPtr<FJsonObject> SessionArguments = Arguments;
	FString RequestedGraph;
	FString RequestedScript;
	const bool bGraphFromScript = Arguments->TryGetStringField(TEXT("graph_name"), RequestedGraph)
		&& Arguments->TryGetStringField(TEXT("script"), RequestedScript)
		&& RequestedScript.Contains(TEXT("func ") + RequestedGraph);
	if (bGraphFromScript)
	{
		SessionArguments = MakeShared<FJsonObject>(*Arguments);
		SessionArguments->RemoveField(TEXT("graph_name"));
	}
	if (!BeginSessionOp(SessionArguments, TEXT("apply_delta"), Params, SessionId, Data, SessionError))
	{
		return SessionError;
	}
	if (bGraphFromScript)
	{
		Params->SetStringField(TEXT("graph_name"), RequestedGraph);
	}
	// Read the op arrays off the unwrapped params, not the raw Arguments, so the
	// legacy nested-"params" envelope keeps working.
	const TSharedPtr<FJsonObject>& Ops = Params;

	FString Script;
	if (Ops->TryGetStringField(TEXT("script"), Script))
	{
		FString ScriptError;
		if (!ParseScript(Script, Data->Blueprint.Get(), nullptr, *Ops, ScriptError))
		{
			return MakeErrorResult(ScriptError);
		}
	}

	UBlueprint* Blueprint = Data->Blueprint.Get();
	UEdGraph* Graph = Data->Graph.Get();
	if (!IsValid(Blueprint) || !IsValid(Graph))
	{
		return MakeErrorResult(TEXT("Blueprint or Graph no longer valid for this session"));
	}

	TArray<FString> Warnings;

	// Undo restores all this call touched, removed nodes and broken links included. Inside
	// an outer transaction only what this call created can be taken back
	const bool bOwnTransaction = !GEditor->IsTransactionActive();
	TOptional<FScopedTransaction> Transaction(InPlace, FText::FromString(TEXT("[Claireon] Apply Blueprint Graph (batch)")));
	Blueprint->Modify();
	const FGuid TransactionId = bOwnTransaction && GUndo ? GUndo->GetContext().TransactionId : FGuid();
	// Taking the edit back leaves the package as clean as it was
	UPackage* Package = Blueprint->GetPackage();
	const bool bWasDirty = Package->IsDirty();

	// Variables and functions come first so the nodes and graph_name below can use them
	TArray<FName> CreatedVariables;
	TArray<UEdGraph*> CreatedFunctions;
	TArray<UEdGraphNode*> CreatedNodesThisCall;
	// Old nodes with a default set here, reported with the changed ones
	TArray<UEdGraphNode*> EditedNodes;
	const auto RollBack = [&]()
	{
		if (bCallerUndoes)
		{
			return;
		}
		ON_SCOPE_EXIT
		{
			// A graph panel adds widgets for new nodes on its next tick, even for nodes taken back by now
			for (UEdGraphNode* Node : CreatedNodesThisCall)
			{
				if (UEdGraph* NodeGraph = Node->GetGraph())
				{
					// The node is out of the graph already, this only tells the panel
					NodeGraph->RemoveNode(Node, /*bBreakAllLinks=*/false, /*bAlwaysMarkDirty=*/false);
				}
			}
			if (!bWasDirty)
			{
				Package->SetDirtyFlag(false);
			}
		};
		if (bOwnTransaction)
		{
			Transaction.Reset();
			// A transaction that changed nothing is dropped on close, the last one is then not ours
			if (GEditor->Trans && GEditor->Trans->GetUndoContext(false).TransactionId == TransactionId)
			{
				GEditor->UndoTransaction(/*bCanRedo=*/false);
			}
			return;
		}
		for (UEdGraphNode* Node : CreatedNodesThisCall)
		{
			if (IsValid(Node) && Graph->Nodes.Contains(Node))
			{
				Data->LastOperationAffectedNodes.Remove(Node->NodeGuid);
				// Links to old nodes go first so none of them keeps a dangling entry
				Node->BreakAllNodeLinks();
				Graph->RemoveNode(Node);
			}
		}
		for (UEdGraph* Function : CreatedFunctions)
		{
			FBlueprintEditorUtils::RemoveGraph(Blueprint, Function, EGraphRemoveFlags::None);
		}
		for (const FName& Variable : CreatedVariables)
		{
			FBlueprintEditorUtils::RemoveMemberVariable(Blueprint, Variable);
		}
		Transaction->Cancel();
	};
	FString MemberError;
	const TArray<TSharedPtr<FJsonValue>>* VariableArray = nullptr;
	if (Ops->TryGetArrayField(TEXT("variables"), VariableArray))
	{
		for (int32 Index = 0; Index < VariableArray->Num() && MemberError.IsEmpty(); ++Index)
		{
			const TSharedPtr<FJsonObject>* Spec = nullptr;
			FString CreateError;
			if (!(*VariableArray)[Index]->TryGetObject(Spec))
			{
				MemberError = FString::Printf(TEXT("variables[%d] is not an object"), Index);
			}
			else if (!ClaireonBlueprintHelpers::CreateVariableFromSpec(Blueprint, *Spec, nullptr, CreateError))
			{
				MemberError = FString::Printf(TEXT("variables[%d]: %s"), Index, *CreateError);
			}
			else
			{
				CreatedVariables.Add(FName((*Spec)->GetStringField(TEXT("variable_name"))));
			}
		}
	}
	// The skeleton class gets the new variables, nodes below bind to them only then
	if (!CreatedVariables.IsEmpty())
	{
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	}
	const TArray<TSharedPtr<FJsonValue>>* FunctionArray = nullptr;
	if (MemberError.IsEmpty() && Ops->TryGetArrayField(TEXT("functions"), FunctionArray))
	{
		// Adding a function moves the session cursor onto it, the cursor stays where it was
		const FBlueprintEditCursor SavedCursor = Data->Cursor;
		const TWeakObjectPtr<UEdGraph> SavedGraph = Data->Graph;
		ClaireonBlueprintGraphTool_AddFunction FunctionTool;
		for (int32 Index = 0; Index < FunctionArray->Num() && MemberError.IsEmpty(); ++Index)
		{
			const TSharedPtr<FJsonObject>* Spec = nullptr;
			if (!(*FunctionArray)[Index]->TryGetObject(Spec))
			{
				MemberError = FString::Printf(TEXT("functions[%d] is not an object"), Index);
				continue;
			}
			const FToolResult Added = FunctionTool.AddFunction_Impl(SessionId, Data, *Spec);
			if (Added.bIsError)
			{
				MemberError = FString::Printf(TEXT("functions[%d]: %s"), Index, *Added.ErrorMessage);
			}
			else
			{
				CreatedFunctions.Add(Data->Graph.Get());
			}
		}
		Data->Cursor = SavedCursor;
		Data->Graph = SavedGraph;
	}

	FString GraphName;
	if (MemberError.IsEmpty() && Ops->TryGetStringField(TEXT("graph_name"), GraphName) && !GraphName.IsEmpty())
	{
		Graph = ClaireonBlueprintHelpers::FindGraphByName(Blueprint, GraphName);
		if (!IsValid(Graph))
		{
			MemberError = FString::Printf(TEXT("No graph named '%s' on this Blueprint."), *GraphName);
		}
	}
	// The rest of the script reads the types of the members made above
	if (MemberError.IsEmpty() && !Script.IsEmpty())
	{
		ParseScript(Script, Blueprint, Graph, *Ops, MemberError);
	}

	const TArray<TSharedPtr<FJsonValue>>* RemovedVariables = nullptr;
	if (MemberError.IsEmpty() && Ops->TryGetArrayField(TEXT("remove_variables"), RemovedVariables))
	{
		for (const TSharedPtr<FJsonValue>& Name : *RemovedVariables)
		{
			if (FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, FName(Name->AsString())) == INDEX_NONE)
			{
				MemberError = FString::Printf(TEXT("remove_variables: no variable '%s' on this Blueprint"), *Name->AsString());
			}
		}
	}

	// An edit written for an older state of the graph would rewire what somebody changed since
	FString Revision;
	if (MemberError.IsEmpty() && Params->TryGetStringField(TEXT("revision"), Revision) && !CreatedFunctions.Contains(Graph)
		&& Revision != ClaireonBlueprintHelpers::GraphRevision(Graph))
	{
		MemberError = FString::Printf(TEXT("Graph '%s' has changed since revision %s was read, read it again (it is %s now)"),
			*Graph->GetName(), *Revision, *ClaireonBlueprintHelpers::GraphRevision(Graph));
	}

	const UEdGraphSchema* Schema = MemberError.IsEmpty() ? Graph->GetSchema() : nullptr;
	if (MemberError.IsEmpty() && !IsValid(Schema))
	{
		MemberError = TEXT("Graph has no schema");
	}
	if (!MemberError.IsEmpty())
	{
		RollBack();
		return MakeErrorResult(MemberError);
	}
	Graph->Modify();

	Data->LastOperationAffectedNodes.Reset();

	// Declared ahead of CancelAndError so the abort report can include them.
	// LocalIdMap/IdMapJson are populated in Phase 3; NodeSpecReport carries one
	// status object per node-spec entry; FailingConnectionIndex is set by the
	// Phase 4 error paths before aborting.
	TMap<FString, UEdGraphNode*> LocalIdMap;
	TSharedPtr<FJsonObject> IdMapJson = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> NodeSpecReport;
	int32 FailingConnectionIndex = INDEX_NONE;

	// Every error return after this point goes through CancelAndError, which rolls the batch back
	// The returned error carries a structured report in Data so callers can see
	// which specs were fine: node_specs (per-spec status, created entries marked
	// rolled back), id_map (local-id -> GUID of the rolled-back nodes), and
	// failing_connection_index when the failure was in the connections phase.
	auto CancelAndError = [&](const FString& Msg)
	{
		RollBack();

		// Report only the specs that failed, the created ones are gone with the rollback
		TArray<TSharedPtr<FJsonValue>> FailedSpecs;
		for (const TSharedPtr<FJsonValue>& SpecVal : NodeSpecReport)
		{
			const TSharedPtr<FJsonObject>* SpecObj = nullptr;
			FString SpecStatus;
			if (SpecVal.IsValid() && SpecVal->TryGetObject(SpecObj) && SpecObj && (*SpecObj).IsValid()
				&& (*SpecObj)->TryGetStringField(TEXT("status"), SpecStatus) && SpecStatus != TEXT("created"))
			{
				FailedSpecs.Add(SpecVal);
			}
		}

		// A script edit names its script line instead of the array index
		FString Shown = Msg;
		for (const TCHAR* Section : { TEXT("nodes"), TEXT("pin_defaults"), TEXT("connections") })
		{
			const FString Prefix = FString(Section) + TEXT("[");
			const int32 Close = Msg.Find(TEXT("]"));
			const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			const int32 Index = Close == INDEX_NONE ? INDEX_NONE : FCString::Atoi(*Msg.Mid(Prefix.Len(), Close - Prefix.Len()));
			double Line = 0;
			if (Msg.StartsWith(Prefix) && Ops->TryGetArrayField(Section, Entries) && Entries->IsValidIndex(Index)
				&& (*Entries)[Index]->TryGetObject(Entry) && (*Entry)->TryGetNumberField(TEXT("script_line"), Line) && Line > 0)
			{
				Shown = FString::Printf(TEXT("script line %d%s"), static_cast<int32>(Line), *Msg.Mid(Close + 1));
			}
		}

		TSharedPtr<FJsonObject> AbortReport = MakeShared<FJsonObject>();
		AbortReport->SetArrayField(TEXT("node_specs"), FailedSpecs);
		if (FailingConnectionIndex != INDEX_NONE)
		{
			AbortReport->SetNumberField(TEXT("failing_connection_index"), FailingConnectionIndex);
		}

		FToolResult ErrResult = MakeErrorResult(Shown);
		ErrResult.Data = AbortReport;
		ErrResult.Warnings = Warnings;
		return ErrResult;
	};

	// Pure nodes behind a pin that loses its wire go with it, the graph text never showed them as nodes
	TSet<UEdGraphNode*> Unread;
	const auto CollectUnread = [&Unread](const UEdGraphPin* Pin)
	{
		TArray<UEdGraphNode*> Used;
		FClaireonGraphExpression::OfPin(Pin, Used);
		Unread.Append(Used);
		return !Used.IsEmpty();
	};

	// ========================================================================
	// Phase 1: Disconnect
	// ========================================================================
	const TArray<TSharedPtr<FJsonValue>>* DisconnectArray = nullptr;
	if (Ops->TryGetArrayField(TEXT("disconnect"), DisconnectArray))
	{
		for (const TSharedPtr<FJsonValue>& Entry : *DisconnectArray)
		{
			const TSharedPtr<FJsonObject>* EntryObj = nullptr;
			if (!Entry.IsValid() || !Entry->TryGetObject(EntryObj) || !EntryObj) continue;

			FString NodeRef, PinName, TargetRef;
			if (!(*EntryObj)->TryGetStringField(TEXT("node"), NodeRef)) continue;
			if (!(*EntryObj)->TryGetStringField(TEXT("pin"), PinName)) continue;
			(*EntryObj)->TryGetStringField(TEXT("target_node"), TargetRef);

			TMap<FString, UEdGraphNode*> EmptyMap;
			FString FindErr;
			UEdGraphNode* Node = BPApplyDelta_ResolveNodeRef(NodeRef, EmptyMap, Graph, FindErr);
			if (!IsValid(Node))
			{
				Warnings.Add(FString::Printf(TEXT("disconnect: %s"), *FindErr));
				continue;
			}

			UEdGraphPin* Pin = BPApplyDelta_FindPinOnNode(Node, PinName, FindErr);
			if (!Pin)
			{
				Warnings.Add(FString::Printf(TEXT("disconnect: %s"), *FindErr));
				continue;
			}

			CollectUnread(Pin);
			if (!TargetRef.IsEmpty())
			{
				UEdGraphNode* Target = BPApplyDelta_ResolveNodeRef(TargetRef, EmptyMap, Graph, FindErr);
				if (IsValid(Target))
				{
					for (int32 i = Pin->LinkedTo.Num() - 1; i >= 0; --i)
					{
						if (Pin->LinkedTo[i] && Pin->LinkedTo[i]->GetOwningNode() == Target)
						{
							Data->LastOperationAffectedNodes.Add(Target->NodeGuid);
							Pin->BreakLinkTo(Pin->LinkedTo[i]);
						}
					}
				}
			}
			else
			{
				for (UEdGraphPin* Linked : Pin->LinkedTo)
				{
					if (Linked && IsValid(Linked->GetOwningNode()))
						Data->LastOperationAffectedNodes.Add(Linked->GetOwningNode()->NodeGuid);
				}
				Pin->BreakAllPinLinks();
			}
			Data->LastOperationAffectedNodes.Add(Node->NodeGuid);
		}
	}

	// ========================================================================
	// Phase 2: Remove
	// ========================================================================
	const TArray<TSharedPtr<FJsonValue>>* RemoveArray = nullptr;
	if (Ops->TryGetArrayField(TEXT("remove_nodes"), RemoveArray))
	{
		TMap<FString, UEdGraphNode*> EmptyMap;
		for (const TSharedPtr<FJsonValue>& Entry : *RemoveArray)
		{
			FString Ref;
			if (!Entry.IsValid() || !Entry->TryGetString(Ref)) continue;

			FString FindErr;
			UEdGraphNode* Node = BPApplyDelta_ResolveNodeRef(Ref, EmptyMap, Graph, FindErr);
			if (!IsValid(Node))
			{
				Warnings.Add(FString::Printf(TEXT("remove: %s"), *FindErr));
				continue;
			}

			for (UEdGraphPin* Pin : Node->Pins)
			{
				if (!Pin) continue;
				CollectUnread(Pin);
				for (UEdGraphPin* Linked : Pin->LinkedTo)
				{
					if (Linked && IsValid(Linked->GetOwningNode()))
						Data->LastOperationAffectedNodes.Add(Linked->GetOwningNode()->NodeGuid);
				}
			}

			Node->BreakAllNodeLinks();
			Graph->RemoveNode(Node);
		}
	}

	// ========================================================================
	// Phase 3: Create
	// ========================================================================
	// LocalIdMap / IdMapJson / NodeSpecReport are declared before CancelAndError
	// (above) so the abort report can include them.
	const TArray<TSharedPtr<FJsonValue>>* NodesArray = nullptr;
	if (Ops->TryGetArrayField(TEXT("nodes"), NodesArray))
	{
		// New nodes start below the old ones, the layout then moves those wired to an old node next to it
		FIntPoint Free(0, 0);
		for (const UEdGraphNode* Node : Graph->Nodes)
		{
			if (!IsValid(Node))
			{
				continue;
			}
			const int32 Height = FMath::Max(Node->NodeHeight, 60 + 26 * Node->Pins.Num());
			Free.X = FMath::Min(Free.X, Node->NodePosX);
			Free.Y = FMath::Max(Free.Y, Node->NodePosY + Height + 100);
		}
		int32 NodeIdx = 0;
		for (const TSharedPtr<FJsonValue>& Entry : *NodesArray)
		{
			const TSharedPtr<FJsonObject>* NodeObj = nullptr;
			if (!Entry.IsValid() || !Entry->TryGetObject(NodeObj) || !NodeObj)
			{
				TSharedPtr<FJsonObject> SpecStatus = MakeShared<FJsonObject>();
				SpecStatus->SetNumberField(TEXT("index"), NodeIdx);
				SpecStatus->SetStringField(TEXT("status"), TEXT("skipped_not_an_object"));
				NodeSpecReport.Add(MakeShared<FJsonValueObject>(SpecStatus));
				++NodeIdx;
				continue;
			}

			FString LocalId;
			if (!(*NodeObj)->TryGetStringField(TEXT("id"), LocalId))
			{
				Warnings.Add(FString::Printf(TEXT("nodes[%d]: missing 'id' — skipped"), NodeIdx));
				TSharedPtr<FJsonObject> SpecStatus = MakeShared<FJsonObject>();
				SpecStatus->SetNumberField(TEXT("index"), NodeIdx);
				SpecStatus->SetStringField(TEXT("status"), TEXT("skipped_missing_id"));
				NodeSpecReport.Add(MakeShared<FJsonValueObject>(SpecStatus));
				++NodeIdx;
				continue;
			}

			FVector2D Position(Free.X + NodeIdx * 300, Free.Y);
			const TSharedPtr<FJsonObject>* PosObj = nullptr;
			if ((*NodeObj)->TryGetObjectField(TEXT("position"), PosObj) && PosObj && (*PosObj).IsValid())
			{
				double X = 0.0, Y = 0.0;
				(*PosObj)->TryGetNumberField(TEXT("x"), X);
				(*PosObj)->TryGetNumberField(TEXT("y"), Y);
				Position = FVector2D(X, Y);
			}

			// Accept animgraph-style {class, properties} in addition to typed-param {node_type, ...}
			// by translating to the existing Generic branch in ClaireonBlueprintNodeFactory.
			// Enables round-trip from get_graph's apply_spec output without caller-side translation.
			TSharedPtr<FJsonObject> NodeParams = *NodeObj;
			if (!NodeParams->HasField(TEXT("node_type")))
			{
				FString ClassName;
				if (NodeParams->TryGetStringField(TEXT("class"), ClassName) && !ClassName.IsEmpty())
				{
					TSharedPtr<FJsonObject> Routed = MakeShared<FJsonObject>();
					// Copy everything the caller provided
					for (const auto& P : NodeParams->Values) Routed->SetField(P.Key, P.Value);
					// Set the Generic branch shape
					Routed->SetStringField(TEXT("node_type"), TEXT("Generic"));
					Routed->SetStringField(TEXT("class_name"), ClassName);
					// Translate `properties` → `node_properties` if the caller used the animgraph key.
					// Factory's Generic branch consumes `node_properties`; leave `properties` alone
					// in case a future case-specific branch reads it.
					const TSharedPtr<FJsonObject>* PropsObj = nullptr;
					if (!NodeParams->HasField(TEXT("node_properties"))
						&& NodeParams->TryGetObjectField(TEXT("properties"), PropsObj) && PropsObj && (*PropsObj).IsValid())
					{
						Routed->SetObjectField(TEXT("node_properties"), *PropsObj);
					}
					NodeParams = Routed;
				}
			}

			// The skeleton class gets a custom event of this call only when something calls it
			FString Called;
			if (!NodeParams->TryGetStringField(TEXT("function_name"), Called))
			{
				NodeParams->TryGetStringField(TEXT("node_type"), Called);
			}
			Called.RemoveFromStart(TEXT("self."));
			const bool bNewEvent = CreatedNodesThisCall.ContainsByPredicate([&Called](const UEdGraphNode* Node)
			{
				const UK2Node_CustomEvent* Event = Cast<UK2Node_CustomEvent>(Node);
				return Event && Event->CustomFunctionName == FName(*Called);
			});
			if (bNewEvent && !Blueprint->SkeletonGeneratedClass->FindFunctionByName(FName(*Called)))
			{
				FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
			}

			ClaireonNodeTypeAlias::ResolveNodeTypeAlias(NodeParams);
			ClaireonMacroShorthand::ResolveIfShorthand(NodeParams);
			ClaireonBlueprintNodeFactory::FCreateResult R = ClaireonBlueprintNodeFactory::CreateNode(
				Blueprint, Graph, NodeParams, Position);

			if (!R.IsOk())
			{
				TSharedPtr<FJsonObject> SpecStatus = MakeShared<FJsonObject>();
				SpecStatus->SetNumberField(TEXT("index"), NodeIdx);
				SpecStatus->SetStringField(TEXT("id"), LocalId);
				SpecStatus->SetStringField(TEXT("status"), TEXT("failed"));
				SpecStatus->SetStringField(TEXT("error"), R.Error);
				NodeSpecReport.Add(MakeShared<FJsonValueObject>(SpecStatus));

				// Carry the failing node's own warnings out with the error. They were
				// only collected on the success path below, so an unresolved
				// function_class -- the actual cause -- was dropped, leaving the
				// caller with the pin guard's generic "compile the Blueprint and
				// retry" advice and no mention of the name that failed to resolve.
				for (const FString& W : R.Warnings)
				{
					Warnings.Add(FString::Printf(TEXT("nodes[%d] '%s': %s"), NodeIdx, *LocalId, *W));
				}

				return CancelAndError(FString::Printf(TEXT("nodes[%d] '%s': %s"), NodeIdx, *LocalId, *R.Error));
			}
			for (const FString& W : R.Warnings)
			{
				Warnings.Add(FString::Printf(TEXT("nodes[%d] '%s': %s"), NodeIdx, *LocalId, *W));
			}
			const UK2Node_CallFunction* CallNode = Cast<UK2Node_CallFunction>(R.Node);
			if (CallNode && NodeParams->HasField(TEXT("script_line")) && !CallNode->GetTargetFunction())
			{
				CreatedNodesThisCall.Add(R.Node);
				const UClass* Owner = CallNode->FunctionReference.GetMemberParentClass(CallNode->GetBlueprintClassFromNode());
				return CancelAndError(FString::Printf(TEXT("nodes[%d]: function '%s' not found on '%s'"), NodeIdx,
					*CallNode->GetFunctionName().ToString(), Owner ? *Owner->GetName() : *Blueprint->GetName()));
			}

			LocalIdMap.Add(LocalId, R.Node);
			// Nodes the statement blocks made on their own have no name worth reporting
			if (!LocalId.StartsWith(TEXT("_")))
			{
				IdMapJson->SetStringField(LocalId, R.Node->NodeGuid.ToString(EGuidFormats::DigitsWithHyphens));
			}
			Data->LastOperationAffectedNodes.Add(R.Node->NodeGuid);
			CreatedNodesThisCall.Add(R.Node);

			{
				TSharedPtr<FJsonObject> SpecStatus = MakeShared<FJsonObject>();
				SpecStatus->SetNumberField(TEXT("index"), NodeIdx);
				SpecStatus->SetStringField(TEXT("id"), LocalId);
				SpecStatus->SetStringField(TEXT("guid"), R.Node->NodeGuid.ToString(EGuidFormats::DigitsWithHyphens));
				SpecStatus->SetStringField(TEXT("status"), TEXT("created"));
				NodeSpecReport.Add(MakeShared<FJsonValueObject>(SpecStatus));
			}

			UE_LOG(LogClaireon, Log, TEXT("[BP ApplyDelta] Created '%s' (%s) → GUID %s"),
				*LocalId,
				*R.Node->GetNodeTitle(ENodeTitleType::ListView).ToString(),
				*R.Node->NodeGuid.ToString());

			++NodeIdx;
		}
	}

	// ========================================================================
	// Phase 3.5: Pin defaults
	// ========================================================================
	// Runs after create (so local ids resolve) and before connect (so a pin that
	// is about to be wired can still be seeded, and so a bad default aborts before
	// any links are made). Failure rolls back the WHOLE batch, matching this tool's
	// all-or-nothing contract -- deliberately NOT apply_spec's per-entry model.
	struct FDeferredDefault
	{
		UEdGraphNode* Node;
		FString PinName;
		FString Value;
		int32 Index;
		bool bBinding = false;
	};
	TArray<FDeferredDefault> DeferredDefaults;
	const auto ApplyDefault = [&](UEdGraphNode* Node, UEdGraphPin* Pin, const FString& Given) -> FString
	{
		// Short names of classes and structs and bare gameplay tags get the form the pin takes
		FString Value = Given;
		const FName Category = Pin->PinType.PinCategory;
		const bool bShortName = !Value.IsEmpty() && Value != TEXT("None") && !Value.Contains(TEXT("/"));
		if (bShortName && (Category == UEdGraphSchema_K2::PC_Class || Category == UEdGraphSchema_K2::PC_SoftClass))
		{
			ClaireonNameResolver::FNameResolveResult Resolved;
			if (const UClass* Class = ClaireonNameResolver::ResolveClassName(Value, nullptr, Resolved))
			{
				Value = Class->GetPathName();
			}
		}
		else if (bShortName && Category == UEdGraphSchema_K2::PC_Object && Pin->PinType.PinSubCategoryObject == UScriptStruct::StaticClass())
		{
			if (const UScriptStruct* Struct = FindFirstObject<UScriptStruct>(*Value))
			{
				Value = Struct->GetPathName();
			}
		}
		else if (bShortName && Pin->PinType.PinSubCategoryObject == FGameplayTag::StaticStruct() && !Value.StartsWith(TEXT("(")))
		{
			Value = FString::Printf(TEXT("(TagName=\"%s\")"), *Value);
		}
		Node->Modify();
		EditedNodes.AddUnique(Node);
		if (const UEdGraphSchema_K2* K2Schema = Cast<const UEdGraphSchema_K2>(Schema))
		{
			K2Schema->TrySetDefaultValue(*Pin, Value);
		}
		else
		{
			Schema->TrySetDefaultValue(*Pin, Value);
		}

		// TrySetDefaultValue swallows validation failures, so confirm the write landed
		if (Pin->DefaultValue != Value && Pin->DefaultObject == nullptr && Pin->DefaultTextValue.IsEmpty())
		{
			return FString::Printf(TEXT("'%s' was rejected as a default for pin '%s'"), *Value, *Pin->PinName.ToString());
		}
		Data->LastOperationAffectedNodes.Add(Node->NodeGuid);
		return FString();
	};
	{
		const TArray<TSharedPtr<FJsonValue>>* PinDefaults = nullptr;
		if (Ops->TryGetArrayField(TEXT("pin_defaults"), PinDefaults) && PinDefaults)
		{
			int32 PinDefaultIdx = 0;
			for (const TSharedPtr<FJsonValue>& Entry : *PinDefaults)
			{
				TSharedPtr<FJsonObject> EntryObj = Entry.IsValid() ? Entry->AsObject() : nullptr;
				if (!EntryObj.IsValid())
				{
					return CancelAndError(FString::Printf(
						TEXT("pin_defaults[%d]: entry is not an object"), PinDefaultIdx));
				}

				FString NodeRef, PinName, Value;
				if (!EntryObj->TryGetStringField(TEXT("node"), NodeRef))
				{
					return CancelAndError(FString::Printf(
						TEXT("pin_defaults[%d]: missing required field 'node'"), PinDefaultIdx));
				}
				if (!EntryObj->TryGetStringField(TEXT("pin"), PinName))
				{
					return CancelAndError(FString::Printf(
						TEXT("pin_defaults[%d]: missing required field 'pin'"), PinDefaultIdx));
				}
				if (!EntryObj->TryGetStringField(TEXT("value"), Value))
				{
					return CancelAndError(FString::Printf(
						TEXT("pin_defaults[%d]: missing required field 'value'"), PinDefaultIdx));
				}

				FString FindErr;
				UEdGraphNode* Node = BPApplyDelta_ResolveNodeRef(NodeRef, LocalIdMap, Graph, FindErr);
				if (!IsValid(Node))
				{
					return CancelAndError(FString::Printf(
						TEXT("pin_defaults[%d] node '%s': %s"), PinDefaultIdx, *NodeRef, *FindErr));
				}

				// Settings and bindings of anim graph nodes have no pin
				bool bBinding = false;
				EntryObj->TryGetBoolField(TEXT("binding"), bBinding);
				FClaireonAnimNodeText::ShowPin(Node, PinName, /*bOnlyPoses=*/true);
				if (bBinding || FClaireonAnimNodeText::IsSetting(Node, PinName))
				{
					// The saved pose a node reads may get its name further down, a new link ends the bindings of its array
					if (bBinding || PinName == TEXT("Cache"))
					{
						DeferredDefaults.Add({ Node, PinName, Value, PinDefaultIdx, bBinding });
					}
					else if (!FClaireonAnimNodeText::Set(Node, PinName, Value, FindErr))
					{
						return CancelAndError(FString::Printf(TEXT("pin_defaults[%d]: %s"), PinDefaultIdx, *FindErr));
					}
					EditedNodes.AddUnique(Node);
					Data->LastOperationAffectedNodes.Add(Node->NodeGuid);
					++PinDefaultIdx;
					continue;
				}

				UEdGraphPin* Pin = BPApplyDelta_FindPinOnNode(Node, PinName, FindErr);
				if (!Pin)
				{
					return CancelAndError(FString::Printf(
						TEXT("pin_defaults[%d] pin '%s': %s"), PinDefaultIdx, *PinName, *FindErr));
				}
				if (Pin->Direction != EGPD_Input)
				{
					return CancelAndError(FString::Printf(
						TEXT("pin_defaults[%d]: cannot set a default on output pin '%s'"), PinDefaultIdx, *PinName));
				}
				// A value takes the place of an expression, a wire from a node of its own has to be cut first
				if (Pin->LinkedTo.Num() > 0 && CollectUnread(Pin))
				{
					Pin->BreakAllPinLinks();
				}
				if (Pin->LinkedTo.Num() > 0)
				{
					return CancelAndError(FString::Printf(
						TEXT("pin_defaults[%d]: cannot set a default on connected pin '%s'"), PinDefaultIdx, *PinName));
				}

				// A wildcard pin gets its type from a wire, its default waits for the connections
				if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard || Node->IsA<UK2Node_EnumEquality>())
				{
					DeferredDefaults.Add({ Node, PinName, Value, PinDefaultIdx });
					++PinDefaultIdx;
					continue;
				}
				const FString DefaultError = ApplyDefault(Node, Pin, Value);
				if (!DefaultError.IsEmpty())
				{
					return CancelAndError(FString::Printf(TEXT("pin_defaults[%d]: %s"), PinDefaultIdx, *DefaultError));
				}
				++PinDefaultIdx;
			}
		}
	}

	// ========================================================================
	// Phase 4: Connect
	// ========================================================================
	// accept the deprecated dict form {connections:[...]} in addition to the
	// correct array form. When a caller passes connections as an object that has a
	// nested "connections" array key, unwrap it and emit a deprecation warning so
	// the caller knows to switch to the array form.
	//
	// The canonical form is a top-level JSON array:
	//   "connections": [ {from, from_pin, to, to_pin}, ... ]
	// The deprecated dict form that arrived from older callers:
	//   "connections": { "connections": [ {from, from_pin, to, to_pin}, ... ] }
	TArray<TSharedPtr<FJsonValue>> ApplySpecDeltaStateTree_UnwrappedConnections; // storage for the unwrapped copy
	const TArray<TSharedPtr<FJsonValue>>* ConnDictFallback = nullptr;
	{
		const TSharedPtr<FJsonObject>* ConnDictPtr = nullptr;
		if (Ops->TryGetObjectField(TEXT("connections"), ConnDictPtr) && ConnDictPtr)
		{
			const TArray<TSharedPtr<FJsonValue>>* InnerArray = nullptr;
			if ((*ConnDictPtr)->TryGetArrayField(TEXT("connections"), InnerArray) && InnerArray)
			{
				Warnings.Add(TEXT("Deprecated: 'connections' was passed as a dict with a nested 'connections' array. Pass connections directly as a JSON array. The inner array was unwrapped for this call."));
				ApplySpecDeltaStateTree_UnwrappedConnections = *InnerArray;
				ConnDictFallback = &ApplySpecDeltaStateTree_UnwrappedConnections;
			}
			else
			{
				Warnings.Add(TEXT("'connections' was passed as an object but no inner 'connections' array was found; 0 connections will be made. Pass connections as a JSON array."));
			}
		}
	}
	int32 ConnectionsMade = 0;
	TArray<UEdGraphNode*> LayoutNodes = CreatedNodesThisCall;
	const TArray<TSharedPtr<FJsonValue>>* ConnArray = nullptr;
	if (!Ops->TryGetArrayField(TEXT("connections"), ConnArray))
	{
		ConnArray = ConnDictFallback;
	}
	if (ConnArray)
	{
		// Connection indices include skipped entries so errors match caller array positions.
		bool bPreferLocalGets = true;
		if (Params.IsValid())
		{
			Params->TryGetBoolField(TEXT("prefer_local_gets"), bPreferLocalGets);
		}

		// Stagger several gets feeding one consumer so they do not stack.
		TMap<UEdGraphNode*, int32> LocalGetStack;

		for (int32 ConnIdx = 0; ConnIdx < ConnArray->Num(); ++ConnIdx)
		{
			const TSharedPtr<FJsonValue>& Entry = (*ConnArray)[ConnIdx];
			const TSharedPtr<FJsonObject>* ConnObj = nullptr;
			if (!Entry.IsValid() || !Entry->TryGetObject(ConnObj) || !ConnObj) continue;

			FString FromRef, FromPinName, ToRef, ToPinName;
			if (!(*ConnObj)->TryGetStringField(TEXT("from"), FromRef) ||
			    !(*ConnObj)->TryGetStringField(TEXT("from_pin"), FromPinName) ||
			    !(*ConnObj)->TryGetStringField(TEXT("to"), ToRef) ||
			    !(*ConnObj)->TryGetStringField(TEXT("to_pin"), ToPinName))
			{
				Warnings.Add(FString::Printf(TEXT("connections[%d] missing from/from_pin/to/to_pin — skipped"), ConnIdx));
				continue;
			}

			FString FindErr;
			UEdGraphNode* FromNode = BPApplyDelta_ResolveNodeRef(FromRef, LocalIdMap, Graph, FindErr);
			if (!IsValid(FromNode))
			{
				FailingConnectionIndex = ConnIdx;
				return CancelAndError(FString::Printf(TEXT("connections[%d] from '%s': %s"), ConnIdx, *FromRef, *FindErr));
			}
			UEdGraphNode* ToNode = BPApplyDelta_ResolveNodeRef(ToRef, LocalIdMap, Graph, FindErr);
			bool bOptional = false;
			if (!IsValid(ToNode) && (*ConnObj)->TryGetBoolField(TEXT("optional"), bOptional) && bOptional)
			{
				continue;
			}
			if (!IsValid(ToNode))
			{
				FailingConnectionIndex = ConnIdx;
				return CancelAndError(FString::Printf(TEXT("connections[%d] to '%s': %s"), ConnIdx, *ToRef, *FindErr));
			}

			// Anim graph nodes named without a pin give and take their pose
			if (FromPinName == TEXT("then") && FromNode->IsA<UAnimGraphNode_Base>())
			{
				FromPinName = TEXT("#out");
			}
			if (ToPinName == TEXT("execute") && ToNode->IsA<UAnimGraphNode_Base>())
			{
				ToPinName = TEXT("#0");
			}
			UEdGraphPin* FromPin = BPApplyDelta_FindPinOnNode(FromNode, FromPinName, FindErr);
			if (!FromPin)
			{
				FailingConnectionIndex = ConnIdx;
				return CancelAndError(FString::Printf(TEXT("connections[%d] %s.%s: %s"), ConnIdx, *FromRef, *FromPinName, *FindErr));
			}
			FClaireonAnimNodeText::ShowPin(ToNode, ToPinName, /*bOnlyPoses=*/false);
			UEdGraphPin* ToPin = BPApplyDelta_FindPinOnNode(ToNode, ToPinName, FindErr);
			if (!ToPin)
			{
				FailingConnectionIndex = ConnIdx;
				return CancelAndError(FString::Printf(TEXT("connections[%d] %s.%s: %s"), ConnIdx, *ToRef, *ToPinName, *FindErr));
			}

			// A link that already exists, directly or through reroute nodes, is left as it is
			bool bAlreadyLinked = false;
			TArray<const UEdGraphPin*> Pending(FromPin->LinkedTo);
			TSet<const UEdGraphNode*> VisitedKnots;
			while (!Pending.IsEmpty() && !bAlreadyLinked)
			{
				const UEdGraphPin* Linked = Pending.Pop();
				bAlreadyLinked = Linked == ToPin;
				const UK2Node_Knot* Knot = Linked ? Cast<UK2Node_Knot>(Linked->GetOwningNodeUnchecked()) : nullptr;
				bool bVisited = true;
				if (Knot)
				{
					VisitedKnots.Add(Knot, &bVisited);
				}
				if (!bVisited)
				{
					Pending.Append(Knot->GetOutputPin()->LinkedTo);
				}
			}
			if (bAlreadyLinked)
			{
				continue;
			}

			// Substitute only eligible parameter and variable reads; computed values must retain demand-time evaluation.
			const bool bParameterSource = ClaireonBlueprintHelpers::IsFunctionParameterSource(FromPin);
			// A get made by this call is placed by the layout, a copy would leave it without wires
			const bool bDistantGetSource = !bParameterSource
				&& !CreatedNodesThisCall.Contains(FromPin->GetOwningNode())
				&& ClaireonBlueprintHelpers::IsDistantVariableGetSource(
					FromPin, ToPin, ClaireonBlueprintHelpers::LocalGetDistanceUnits);

			// Journal a synthesized get only after its connection succeeds.
			UEdGraphNode* SynthesizedGetNode = nullptr;

			if (bPreferLocalGets && (bParameterSource || bDistantGetSource))
			{
				const int32 StackIndex = LocalGetStack.FindOrAdd(ToPin->GetOwningNode(), 0)++;
				UEdGraphPin* LocalGet = bParameterSource
					? ClaireonBlueprintHelpers::EmitLocalParameterGet(Graph, FromPin, ToPin, StackIndex)
					: ClaireonBlueprintHelpers::EmitAdjacentVariableGet(Graph, FromPin, ToPin, StackIndex);
				if (LocalGet)
				{
					if (Schema->CanCreateConnection(LocalGet, ToPin).Response != CONNECT_RESPONSE_DISALLOW)
					{
						SynthesizedGetNode = LocalGet->GetOwningNode();
						FromPin = LocalGet;

						Warnings.Add(FString::Printf(
							TEXT("connections[%d]: sourced %s.%s from a new get placed next to '%s' (prefer_local_gets), node_guid=%s. Set prefer_local_gets=false for a literal wire."),
							ConnIdx, *FromRef, *FromPinName,
							*ToNode->GetNodeTitle(ENodeTitleType::ListView).ToString(),
							IsValid(SynthesizedGetNode)
								? *SynthesizedGetNode->NodeGuid.ToString(EGuidFormats::DigitsWithHyphens)
								: TEXT("<unknown>")));
					}
					else
					{
						// Substitution would not connect; keep the literal wire rather
						// than silently dropping the connection.
						LocalGet->GetOwningNode()->DestroyNode();
					}
				}
			}

			const FPinConnectionResponse Resp = Schema->CanCreateConnection(FromPin, ToPin);
			if (Resp.Response == CONNECT_RESPONSE_DISALLOW)
			{
				FailingConnectionIndex = ConnIdx;
				return CancelAndError(FString::Printf(TEXT("connections[%d]: cannot connect %s.%s → %s.%s: %s"),
					ConnIdx, *FromRef, *FromPinName, *ToRef, *ToPinName, *Resp.Message.ToString()));
			}

			if (Resp.Response == CONNECT_RESPONSE_BREAK_OTHERS_B)
			{
				CollectUnread(ToPin);
			}
			if (Resp.Response == CONNECT_RESPONSE_BREAK_OTHERS_A) FromPin->BreakAllPinLinks();
			if (Resp.Response == CONNECT_RESPONSE_BREAK_OTHERS_B) ToPin->BreakAllPinLinks();

			if (!Schema->TryCreateConnection(FromPin, ToPin))
			{
				FailingConnectionIndex = ConnIdx;
				return CancelAndError(FString::Printf(TEXT("connections[%d]: TryCreateConnection failed: %s.%s → %s.%s"),
					ConnIdx, *FromRef, *FromPinName, *ToRef, *ToPinName));
			}

			Data->LastOperationAffectedNodes.Add(FromNode->NodeGuid);
			Data->LastOperationAffectedNodes.Add(ToNode->NodeGuid);

			// Include synthesized nodes in the affected-node journal.
			if (IsValid(SynthesizedGetNode))
			{
				Data->LastOperationAffectedNodes.Add(SynthesizedGetNode->NodeGuid);
				LayoutNodes.Add(SynthesizedGetNode);
			}
			++ConnectionsMade;
		}
	}
	for (const FDeferredDefault& Deferred : DeferredDefaults)
	{
		FString DefaultError;
		const bool bSetting = Deferred.bBinding || FClaireonAnimNodeText::IsSetting(Deferred.Node, Deferred.PinName);
		UEdGraphPin* Pin = bSetting ? nullptr : BPApplyDelta_FindPinOnNode(Deferred.Node, Deferred.PinName, DefaultError);
		if (Deferred.bBinding)
		{
			FClaireonAnimNodeText::Bind(Deferred.Node, Deferred.PinName, Deferred.Value, DefaultError);
		}
		else if (bSetting)
		{
			FClaireonAnimNodeText::Set(Deferred.Node, Deferred.PinName, Deferred.Value, DefaultError);
		}
		else if (Pin && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard)
		{
			DefaultError = FString::Printf(TEXT("pin '%s' has no type yet, wire one of the wildcard pins of the node first"), *Deferred.PinName);
		}
		else if (Pin)
		{
			DefaultError = ApplyDefault(Deferred.Node, Pin, Deferred.Value);
		}
		if (!DefaultError.IsEmpty())
		{
			return CancelAndError(FString::Printf(TEXT("pin_defaults[%d]: %s"), Deferred.Index, *DefaultError));
		}
	}

	for (bool bRemoved = true; bRemoved;)
	{
		bRemoved = false;
		for (auto It = Unread.CreateIterator(); It; ++It)
		{
			UEdGraphNode* Node = *It;
			const bool bRead = Node->Pins.ContainsByPredicate([](const UEdGraphPin* Pin) { return Pin->Direction == EGPD_Output && !Pin->LinkedTo.IsEmpty(); });
			if (!bRead && Graph->Nodes.Contains(Node))
			{
				Data->LastOperationAffectedNodes.Remove(Node->NodeGuid);
				EditedNodes.Remove(Node);
				Node->Modify();
				Node->BreakAllNodeLinks();
				Graph->RemoveNode(Node);
				It.RemoveCurrent();
				bRemoved = true;
			}
		}
	}

	bool bAutoLayout = true;
	if (Params.IsValid())
	{
		Params->TryGetBoolField(TEXT("auto_layout"), bAutoLayout);
	}
	// A dry run does every step, reports and takes it back. Laying it out would move the remembered graph state
	bool bDryRun = false;
	Params->TryGetBoolField(TEXT("dry_run"), bDryRun);
	bAutoLayout = bAutoLayout && !bDryRun;
	// Created nodes and the old ones this call rewired
	TArray<UEdGraphNode*> Changed;
	const bool bRemembered = ClaireonBlueprintHelpers::FindChangedNodes(Graph, Changed);
	for (UEdGraphNode* Node : LayoutNodes)
	{
		Changed.AddUnique(Node);
	}
	if (bAutoLayout)
	{
		// So no bp_format is needed after it
		ClaireonBlueprintHelpers::AutoLayoutNodes(Graph, Changed);
		if (bRemembered)
		{
			ClaireonBlueprintHelpers::RememberGraphState(Graph, true);
		}
	}

	// Comment boxes go around their nodes once those have their final place
	const TArray<TSharedPtr<FJsonValue>>* CommentArray = nullptr;
	if (Ops->TryGetArrayField(TEXT("comments"), CommentArray))
	{
		for (int32 Index = 0; Index < CommentArray->Num(); ++Index)
		{
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* MemberRefs = nullptr;
			if (!(*CommentArray)[Index]->TryGetObject(Entry) || !(*Entry)->TryGetArrayField(TEXT("nodes"), MemberRefs))
			{
				return CancelAndError(FString::Printf(TEXT("comments[%d] needs {text, nodes: [...]}"), Index));
			}
			TArray<UEdGraphNode*> Members;
			for (const TSharedPtr<FJsonValue>& Ref : *MemberRefs)
			{
				FString FindErr;
				UEdGraphNode* Member = BPApplyDelta_ResolveNodeRef(Ref->AsString(), LocalIdMap, Graph, FindErr);
				if (!Member)
				{
					return CancelAndError(FString::Printf(TEXT("comments[%d] %s: %s"), Index, *Ref->AsString(), *FindErr));
				}
				Members.Add(Member);
			}
			UEdGraphNode_Comment* Comment = ClaireonBlueprintHelpers::AddCommentAround(Graph, Members, (*Entry)->GetStringField(TEXT("text")));
			CreatedNodesThisCall.Add(Comment);
			Data->LastOperationAffectedNodes.Add(Comment->NodeGuid);
		}
	}

	// Values of the class and its components
	const TArray<TSharedPtr<FJsonValue>>* DefaultArray = nullptr;
	int32 DefaultsSet = 0;
	if (Ops->TryGetArrayField(TEXT("class_defaults"), DefaultArray))
	{
		for (const TSharedPtr<FJsonValue>& Value : *DefaultArray)
		{
			const TSharedPtr<FJsonObject> Entry = Value->AsObject();
			const FString Line = Entry->GetStringField(TEXT("line"));
			FString Component;
			FString Rest;
			ClaireonBlueprintHelpers::FResolvedComponentTemplate Template;
			ClaireonPropertyResolver::FResolvedProperty Resolved;
			FString Failure;
			// A component of a parent Blueprint gets its values in this Blueprint, as in the details panel
			if (Line.Split(TEXT("."), &Component, &Rest) && ClaireonBlueprintHelpers::ResolveComponentTemplate(Blueprint, FName(*Component), /*bForWrite=*/true, Template, Failure))
			{
				Resolved.TargetObject = Template.Template;
			}
			else
			{
				Failure.Reset();
				const FString Path = Entry->GetStringField(TEXT("property"));
				if (ClaireonPropertyResolver::ResolvePropertyOnBlueprintCDO(Blueprint, Path, Resolved, Failure))
				{
					Rest = Resolved.RemainingPath + Line.Mid(Path.Len());
				}
			}
			if (Resolved.TargetObject)
			{
				// Without the flag Modify keeps nothing for the undo of a class default object
				Resolved.TargetObject->SetFlags(RF_Transactional);
				Resolved.TargetObject->Modify();
				FClaireonPropertyText::Apply(Resolved.TargetObject, Rest, Failure);
			}
			if (!Failure.IsEmpty())
			{
				return CancelAndError(FString::Printf(TEXT("script line %d: property '%s': %s"), static_cast<int32>(Entry->GetNumberField(TEXT("script_line"))),
					*Entry->GetStringField(TEXT("property")), *Failure));
			}
			++DefaultsSet;
		}
	}

	// Variables go last, nothing after this can fail and bring them back
	if (RemovedVariables)
	{
		for (const TSharedPtr<FJsonValue>& Name : *RemovedVariables)
		{
			FBlueprintEditorUtils::RemoveMemberVariable(Blueprint, FName(Name->AsString()));
		}
	}

	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	Graph->NotifyGraphChanged();

	// Force full response (sidesteps per-op snapshot path in BuildStateResponse)
	Data->ResponseMode = TEXT("full");
	Data->Cursor.LastOperationStatus = FString::Printf(
		TEXT("Applied BP graph: %d nodes created, %d connection(s) made"),
		LocalIdMap.Num(), ConnectionsMade);
	if (!CreatedVariables.IsEmpty() || !CreatedFunctions.IsEmpty() || (RemovedVariables && !RemovedVariables->IsEmpty()))
	{
		Data->Cursor.LastOperationStatus += FString::Printf(TEXT(", %d variable(s) and %d function(s) added, %d variable(s) removed"),
			CreatedVariables.Num(), CreatedFunctions.Num(), RemovedVariables ? RemovedVariables->Num() : 0);
	}
	if (DefaultsSet > 0)
	{
		Data->Cursor.LastOperationStatus += FString::Printf(TEXT(", %d class default(s) set"), DefaultsSet);
	}
	if (!Data->CheckedOutBy.IsEmpty())
	{
		Warnings.Add(FString::Printf(TEXT("Checked out by %s, edits cannot be saved here"), *Data->CheckedOutBy));
		Data->CheckedOutBy.Reset();
	}

	// Build response by reusing the bp session response builder -- we go through
	// our own tool's data pointer to reach the private BuildStateResponse. Since we don't
	// subclass, we replicate the structure here minimally: put the key info in Data.
	TSharedPtr<FJsonObject> OutData = MakeShared<FJsonObject>();
	OutData->SetStringField(TEXT("session_id"), SessionId);
	OutData->SetStringField(TEXT("blueprint"), Blueprint->GetPathName());
	OutData->SetStringField(TEXT("graph"), Graph->GetName());
	OutData->SetNumberField(TEXT("nodes_created"), LocalIdMap.Num());
	OutData->SetNumberField(TEXT("connections_made"), ConnectionsMade);
	OutData->SetStringField(TEXT("status"), Data->Cursor.LastOperationStatus);
	if (IdMapJson->Values.Num() > 0)
	{
		OutData->SetObjectField(TEXT("id_map"), IdMapJson);
	}

	// The touched nodes in bp_get_graph text, so the result needs no second read
	// The changed text comes back on request and on a dry run, a plain edit answers with status and id_map
	FString ResponseMode;
	Params->TryGetStringField(TEXT("response_mode"), ResponseMode);
	if (ResponseMode == TEXT("changed") || ResponseMode == TEXT("full") || (bDryRun && ResponseMode != TEXT("status")))
	{
		for (UEdGraphNode* Node : EditedNodes)
		{
			Changed.AddUnique(Node);
		}
		TArray<UEdGraphNode*> Report = Changed.FilterByPredicate([Graph](const UEdGraphNode* Node)
		{
			return IsValid(Node) && Graph->Nodes.Contains(Node);
		});
		if (Report.Num() > 40)
		{
			OutData->SetNumberField(TEXT("changed_nodes_total"), Report.Num());
			Report.SetNum(40);
		}
		if (!Report.IsEmpty())
		{
			OutData->SetStringField(TEXT("changed"), ClaireonTool_GetBlueprintGraph::BuildGraphText(Graph, Report, /*bFull=*/false, /*bIncludeDefaults=*/true));
		}
	}

	if (bDryRun)
	{
		for (const UEdGraphNode* Node : CreatedNodesThisCall)
		{
			Data->LastOperationAffectedNodes.Remove(Node->NodeGuid);
		}
		RollBack();
		// The new nodes are gone, their GUIDs name nothing
		OutData->RemoveField(TEXT("id_map"));
		Data->Cursor.LastOperationStatus.ReplaceInline(TEXT("Applied BP graph:"), TEXT("Dry run passed, nothing changed. Would apply:"));
		OutData->SetStringField(TEXT("status"), Data->Cursor.LastOperationStatus);
		FToolResult DryResult = MakeSuccessResult(OutData, Data->Cursor.LastOperationStatus);
		DryResult.Warnings = Warnings;
		return DryResult;
	}

	bool bCompile = false;
	Params->TryGetBoolField(TEXT("compile"), bCompile);
	bool bSave = false;
	Params->TryGetBoolField(TEXT("save"), bSave);
	bool bCompiled = true;
	if (bCompile || bSave)
	{
		// The edit is committed first, the compile is not part of the undo step
		Transaction.Reset();
		FCompilerResultsLog CompilerLog;
		FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipSave, &CompilerLog);
		TArray<TSharedPtr<FJsonValue>> Problems;
		for (const TSharedRef<FTokenizedMessage>& Message : CompilerLog.Messages)
		{
			const EMessageSeverity::Type Severity = Message->GetSeverity();
			if (Problems.Num() < 10 && (Severity == EMessageSeverity::Error || Severity == EMessageSeverity::Warning))
			{
				// The node a message points at, by the 8 hex id bp_get_graph shows
				FString NodeId;
				for (const TSharedRef<IMessageToken>& Token : Message->GetMessageTokens())
				{
					if (Token->GetType() != EMessageToken::EdGraph || !NodeId.IsEmpty())
					{
						continue;
					}
					const UEdGraphNode* Node = Cast<UEdGraphNode>(StaticCastSharedRef<FEdGraphToken>(Token)->GetGraphObject());
					if (const UEdGraphPin* Pin = StaticCastSharedRef<FEdGraphToken>(Token)->GetPin())
					{
						Node = Pin->GetOwningNodeUnchecked();
					}
					if (Node)
					{
						NodeId = Node->NodeGuid.ToString(EGuidFormats::Digits).Left(8) + TEXT(" ");
					}
				}
				Problems.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s: %s%s"),
					Severity == EMessageSeverity::Error ? TEXT("error") : TEXT("warning"), *NodeId, *Message->ToText().ToString())));
			}
		}
		OutData->SetArrayField(TEXT("compile"), Problems);
		Data->Cursor.LastOperationStatus += FString::Printf(TEXT(", compiled: %d error(s), %d warning(s)"),
			CompilerLog.NumErrors, CompilerLog.NumWarnings);
		bCompiled = CompilerLog.NumErrors == 0;
	}
	if (bSave)
	{
		FString SaveResult = TEXT("the Blueprint does not compile");
		const bool bSaved = bCompiled && CompileAndSaveSession(Data, SaveResult, Warnings);
		OutData->SetBoolField(TEXT("saved"), bSaved);
		Data->Cursor.LastOperationStatus += bSaved ? FString(TEXT(", saved")) : TEXT(", NOT saved: ") + SaveResult;
	}
	OutData->SetStringField(TEXT("status"), Data->Cursor.LastOperationStatus);
	OutData->SetStringField(TEXT("revision"), ClaireonBlueprintHelpers::GraphRevision(Graph));

	FToolResult Result = MakeSuccessResult(OutData, Data->Cursor.LastOperationStatus);
	Result.Warnings = Warnings;
	return Result;
}

int32 ClaireonTool_ApplyBlueprintDelta::FindOutsideQuotes(const FString& Text, const TCHAR* Needle)
{
	const int32 NeedleLen = FCString::Strlen(Needle);
	bool bQuoted = false;
	for (int32 I = 0; I + NeedleLen <= Text.Len(); ++I)
	{
		if (bQuoted && Text[I] == TEXT('\\'))
		{
			++I;
		}
		else if (Text[I] == TEXT('"'))
		{
			bQuoted = !bQuoted;
		}
		else if (!bQuoted && FCString::Strncmp(*Text + I, Needle, NeedleLen) == 0)
		{
			return I;
		}
	}
	return INDEX_NONE;
}

FString ClaireonTool_ApplyBlueprintDelta::Unquote(const FString& Text)
{
	const FString Trimmed = Text.TrimStartAndEnd();
	if (Trimmed.Len() >= 2 && Trimmed.StartsWith(TEXT("\"")) && Trimmed.EndsWith(TEXT("\"")))
	{
		return Trimmed.Mid(1, Trimmed.Len() - 2).ReplaceEscapedCharWithChar();
	}
	return Trimmed;
}

TArray<FString> ClaireonTool_ApplyBlueprintDelta::Tokenize(const FString& Text)
{
	TArray<FString> Tokens;
	FString Current;
	bool bQuoted = false;
	int32 Depth = 0;
	for (int32 I = 0; I < Text.Len(); ++I)
	{
		const TCHAR C = Text[I];
		if (bQuoted && C == TEXT('\\') && I + 1 < Text.Len())
		{
			Current.AppendChar(C);
			Current.AppendChar(Text[++I]);
			continue;
		}
		if (C == TEXT('"'))
		{
			bQuoted = !bQuoted;
		}
		else if (!bQuoted && (C == TEXT('{') || C == TEXT('[')))
		{
			++Depth;
		}
		else if (!bQuoted && (C == TEXT('}') || C == TEXT(']')))
		{
			--Depth;
		}
		if (!bQuoted && Depth <= 0 && FChar::IsWhitespace(C))
		{
			if (!Current.IsEmpty())
			{
				Tokens.Add(Current);
				Current.Reset();
			}
			continue;
		}
		Current.AppendChar(C);
	}
	if (!Current.IsEmpty())
	{
		Tokens.Add(Current);
	}
	return Tokens;
}

void ClaireonTool_ApplyBlueprintDelta::ParseEndpoint(const FString& Text, const TCHAR* DefaultPin, FString& OutNode, FString& OutPin)
{
	const FString Trimmed = Text.TrimStartAndEnd();
	const int32 Dot = FindOutsideQuotes(Trimmed, TEXT("."));
	if (Dot == INDEX_NONE)
	{
		OutNode = Unquote(Trimmed);
		OutPin = DefaultPin;
		return;
	}
	OutNode = Unquote(Trimmed.Left(Dot));
	OutPin = Unquote(Trimmed.Mid(Dot + 1));
}

bool ClaireonTool_ApplyBlueprintDelta::ParseScript(const FString& Script, const UBlueprint* Blueprint, const UEdGraph* Graph, FJsonObject& Ops, FString& OutError)
{
	TArray<TSharedPtr<FJsonValue>> Nodes;
	TArray<TSharedPtr<FJsonValue>> PinDefaults;
	TArray<TSharedPtr<FJsonValue>> ClassDefaults;
	TArray<TSharedPtr<FJsonValue>> Connections;
	TArray<TSharedPtr<FJsonValue>> Disconnects;
	TArray<TSharedPtr<FJsonValue>> Removals;
	TArray<TSharedPtr<FJsonValue>> Variables;
	TArray<TSharedPtr<FJsonValue>> VariableRemovals;
	TArray<TSharedPtr<FJsonValue>> Functions;
	TArray<TSharedPtr<FJsonValue>> Comments;
	const TArray<TSharedPtr<FJsonValue>>* Existing = nullptr;
	if (Ops.TryGetArrayField(TEXT("nodes"), Existing)) { Nodes = *Existing; }
	if (Ops.TryGetArrayField(TEXT("pin_defaults"), Existing)) { PinDefaults = *Existing; }
	if (Ops.TryGetArrayField(TEXT("connections"), Existing)) { Connections = *Existing; }
	if (Ops.TryGetArrayField(TEXT("disconnect"), Existing)) { Disconnects = *Existing; }
	if (Ops.TryGetArrayField(TEXT("remove_nodes"), Existing)) { Removals = *Existing; }
	if (Ops.TryGetArrayField(TEXT("variables"), Existing)) { Variables = *Existing; }
	if (Ops.TryGetArrayField(TEXT("remove_variables"), Existing)) { VariableRemovals = *Existing; }
	if (Ops.TryGetArrayField(TEXT("functions"), Existing)) { Functions = *Existing; }
	if (Ops.TryGetArrayField(TEXT("comments"), Existing)) { Comments = *Existing; }

	FString Where;
	FString CurrentNode;
	// key=value tokens, @x,y a position, values in {} or [] are JSON
	const auto ParseKeyValues = [&Where, &OutError](const TArray<FString>& Tokens, int32 First, FJsonObject& Spec)
	{
		for (int32 I = First; I < Tokens.Num(); ++I)
		{
			const FString& Token = Tokens[I];
			FString Key, Value;
			if (Token.StartsWith(TEXT("@")) && Token.Mid(1).Split(TEXT(","), &Key, &Value))
			{
				TSharedPtr<FJsonObject> Position = MakeShared<FJsonObject>();
				Position->SetNumberField(TEXT("x"), FCString::Atod(*Key));
				Position->SetNumberField(TEXT("y"), FCString::Atod(*Value));
				Spec.SetObjectField(TEXT("position"), Position);
				continue;
			}
			if (!Token.Split(TEXT("="), &Key, &Value) || Key.IsEmpty())
			{
				OutError = FString::Printf(TEXT("%s: '%s' is not key=value or @x,y"), *Where, *Token);
				return false;
			}
			if (Value.StartsWith(TEXT("{")) || Value.StartsWith(TEXT("[")))
			{
				TSharedPtr<FJsonValue> Parsed;
				if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Value), Parsed) || !Parsed.IsValid())
				{
					OutError = FString::Printf(TEXT("%s: value of '%s' is not valid JSON"), *Where, *Key);
					return false;
				}
				Spec.SetField(Key, Parsed);
			}
			else if (Value == TEXT("true") || Value == TEXT("false"))
			{
				Spec.SetBoolField(Key, Value == TEXT("true"));
			}
			else if (Value.IsNumeric())
			{
				Spec.SetNumberField(Key, FCString::Atod(*Value));
			}
			else
			{
				Spec.SetStringField(Key, Unquote(Value));
			}
		}
		return true;
	};

	// 'pin <- bind(Path)' of an anim graph node
	const auto AddBinding = [&PinDefaults](const FString& Text, const FString& Node, const FString& Pin)
	{
		FString Path = Text.TrimStartAndEnd();
		if (!Path.RemoveFromStart(TEXT("bind(")) || !Path.RemoveFromEnd(TEXT(")")))
		{
			return false;
		}
		TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("node"), Node);
		Entry->SetStringField(TEXT("pin"), Pin);
		Entry->SetStringField(TEXT("value"), Path);
		Entry->SetBoolField(TEXT("binding"), true);
		PinDefaults.Add(MakeShared<FJsonValueObject>(Entry));
		return true;
	};

	TArray<FString> Lines;
	Script.ParseIntoArrayLines(Lines, false);
	// Indents count from the least indented line, a script inside indented code shifts every line
	const auto IndentOf = [](const FString& Text)
	{
		int32 Indent = 0;
		while (Indent < Text.Len() && FChar::IsWhitespace(Text[Indent]))
		{
			++Indent;
		}
		return Indent;
	};
	int32 BaseIndent = MAX_int32;
	for (const FString& Text : Lines)
	{
		if (!Text.TrimStart().IsEmpty() && !Text.TrimStart().StartsWith(TEXT("#")))
		{
			BaseIndent = FMath::Min(BaseIndent, IndentOf(Text));
		}
	}
	const auto CleanLine = [](const FString& Text)
	{
		const int32 Hash = FindOutsideQuotes(Text, TEXT("#"));
		return (Hash == INDEX_NONE ? Text : Text.Left(Hash)).TrimStartAndEnd();
	};
	// Expressions may name nodes and variables of the script, also those written further down
	FClaireonScriptBlocks Blocks(Blueprint, Graph, Nodes, PinDefaults, Connections);
	for (const FString& Text : Lines)
	{
		const TArray<FString> Words = IndentOf(Text) == BaseIndent ? Tokenize(CleanLine(Text)) : TArray<FString>();
		if (Words.Num() > 2 && Words[1] == TEXT("="))
		{
			Blocks.NodeIds.Add(Words[0]);
		}
	}
	const auto BlockError = [&Blocks, &Lines]()
	{
		const FString Text = Lines.IsValidIndex(Blocks.ErrorLine - 1) ? Lines[Blocks.ErrorLine - 1].TrimStartAndEnd() : FString();
		return FString::Printf(TEXT("script line %d '%s': %s"), Blocks.ErrorLine, *Text, *Blocks.Error);
	};
	// Entries remember the script line they came from, errors name it
	int32 LastLine = 0;
	const auto StampLine = [&LastLine](TArray<TSharedPtr<FJsonValue>>& Entries)
	{
		for (const TSharedPtr<FJsonValue>& Value : Entries)
		{
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			if (Value->TryGetObject(Entry) && !(*Entry)->HasField(TEXT("script_line")))
			{
				(*Entry)->SetNumberField(TEXT("script_line"), LastLine);
			}
		}
	};
	for (int32 LineIdx = 0; LineIdx <= Lines.Num(); ++LineIdx)
	{
		StampLine(Nodes);
		StampLine(PinDefaults);
		StampLine(Connections);
		if (LineIdx == Lines.Num())
		{
			break;
		}
		LastLine = LineIdx + 1;
		FString Line = CleanLine(Lines[LineIdx]);
		if (Line.IsEmpty())
		{
			continue;
		}
		Where = FString::Printf(TEXT("script line %d '%s'"), LineIdx + 1, *Line);

		// Text as bp_get_graph writes it: a node line picks the node, its indented pin lines edit it
		const bool bIndented = IndentOf(Lines[LineIdx]) > BaseIndent;
		// Blueprint level commands, a word followed by '=' is a node id instead
		const TArray<FString> Words = Tokenize(Line);
		const FString Command = !bIndented && Words.Num() > 1 && Words[1] != TEXT("=") ? Words[0] : FString();
		const bool bMember = Command == TEXT("var") || Command == TEXT("delvar") || Command == TEXT("func");
		if (bMember == (Graph != nullptr))
		{
			if (!bIndented)
			{
				CurrentNode.Reset();
			}
			continue;
		}
		if (!bIndented && FClaireonScriptBlocks::IsBlockHeader(Line))
		{
			TArray<FClaireonScriptBlocks::FLine> Block;
			for (int32 Next = LineIdx; Next < Lines.Num() && (Next == LineIdx || CleanLine(Lines[Next]).IsEmpty() || IndentOf(Lines[Next]) > BaseIndent); ++Next)
			{
				if (!CleanLine(Lines[Next]).IsEmpty())
				{
					Block.Add({ Next + 1, IndentOf(Lines[Next]), CleanLine(Lines[Next]) });
				}
			}
			if (!Blocks.Build(Block))
			{
				OutError = BlockError();
				return false;
			}
			CurrentNode.Reset();
			LineIdx = Block.Last().Number - 1;
			continue;
		}
		if (bIndented && !CurrentNode.IsEmpty())
		{
			FString Body = Line;
			Body.RemoveFromStart(TEXT("out "));
			const auto StripType = [](const FString& Text)
			{
				const int32 Colon = FindOutsideQuotes(Text, TEXT(" : "));
				return (Colon == INDEX_NONE ? Text : Text.Left(Colon)).TrimStartAndEnd();
			};
			const int32 Back = FindOutsideQuotes(Body, TEXT("<-"));
			const int32 Arrow = FindOutsideQuotes(Body, TEXT("->"));
			const int32 Assign = FindOutsideQuotes(Body, TEXT("="));
			if (Back != INDEX_NONE || Arrow != INDEX_NONE)
			{
				const bool bIncoming = Back != INDEX_NONE;
				const FString Pin = Unquote(StripType(Body.Left(bIncoming ? Back : Arrow)));
				if (bIncoming && AddBinding(Body.Mid(Back + 2), CurrentNode, Pin))
				{
					continue;
				}
				if (bIncoming && Blocks.IsUnchanged(Body.Mid(Back + 2), CurrentNode, Pin))
				{
					continue;
				}
				if (bIncoming && Blocks.IsExpression(StripType(Body.Mid(Back + 2))))
				{
					if (!Blocks.Assign(StripType(Body.Mid(Back + 2)), CurrentNode, Pin, LineIdx + 1))
					{
						OutError = BlockError();
						return false;
					}
					continue;
				}
				TArray<FString> Others;
				StripType(Body.Mid((bIncoming ? Back : Arrow) + 2)).ParseIntoArray(Others, TEXT(","));
				for (const FString& Other : Others)
				{
					FString OtherNode, OtherPin;
					ParseEndpoint(Other.TrimStartAndEnd(), bIncoming ? TEXT("then") : TEXT("execute"), OtherNode, OtherPin);
					TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
					Entry->SetStringField(TEXT("from"), bIncoming ? OtherNode : CurrentNode);
					Entry->SetStringField(TEXT("from_pin"), bIncoming ? OtherPin : Pin);
					Entry->SetStringField(TEXT("to"), bIncoming ? CurrentNode : OtherNode);
					Entry->SetStringField(TEXT("to_pin"), bIncoming ? Pin : OtherPin);
					Connections.Add(MakeShared<FJsonValueObject>(Entry));
				}
			}
			else if (Assign != INDEX_NONE)
			{
				TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("node"), CurrentNode);
				Entry->SetStringField(TEXT("pin"), Unquote(Body.Left(Assign).TrimStartAndEnd()));
				Entry->SetStringField(TEXT("value"), Unquote(StripType(Body.Mid(Assign + 1))));
				PinDefaults.Add(MakeShared<FJsonValueObject>(Entry));
			}
			continue;
		}
		CurrentNode.Reset();

		// A bp_get_graph node line starts with the GUID id, the rest of it describes the node
		const bool bHexId = Words.Num() > 0 && Words[0].Len() >= 8
			&& !Words[0].Contains(TEXT(".")) && Words[0].Len() == FCString::Strspn(*Words[0], TEXT("0123456789ABCDEFabcdef"));
		if (bHexId && (Words.Num() == 1 || (Words[1] != TEXT("=") && Words[1] != TEXT("->"))))
		{
			CurrentNode = Words[0];
			const int32 Kind = Words.IndexOfByPredicate([](const FString& Word)
			{
				return Word.StartsWith(TEXT("{")) || Word.StartsWith(TEXT("fn=")) || Word.StartsWith(TEXT("get=")) || Word.StartsWith(TEXT("set=")) || Word.StartsWith(TEXT("cast="))
					|| Word.StartsWith(TEXT("event=")) || Word.StartsWith(TEXT("custom_event=")) || Word.StartsWith(TEXT("macro=")) || Word.StartsWith(TEXT("parent="));
			});
			TMap<FString, UEdGraphNode*> NoIds;
			FString NotFound;
			if (Kind == INDEX_NONE || BPApplyDelta_ResolveNodeRef(CurrentNode, NoIds, const_cast<UEdGraph*>(Graph), NotFound))
			{
				continue;
			}
			// Text of another graph, the node is made here from what the line says about it
			Line = CurrentNode + TEXT(" =");
			for (int32 I = Kind; I < Words.Num() && Words[I] != TEXT("//"); ++I)
			{
				Line += TEXT(" ") + Words[I];
			}
		}

		if (Command == TEXT("default"))
		{
			const int32 Assign = FindOutsideQuotes(Line, TEXT("="));
			if (Assign == INDEX_NONE)
			{
				OutError = Where + TEXT(": expected 'default Name = value' or 'default Component.Name = value'");
				return false;
			}
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("property"), Line.Mid(8, Assign - (Line[Assign - 1] == TEXT('+') ? 9 : 8)).TrimStartAndEnd());
			Entry->SetStringField(TEXT("line"), Line.Mid(8).TrimStart());
			Entry->SetNumberField(TEXT("script_line"), LineIdx + 1);
			ClassDefaults.Add(MakeShared<FJsonValueObject>(Entry));
			continue;
		}
		if (Command == TEXT("var"))
		{
			if (Words.Num() < 3)
			{
				OutError = Where + TEXT(": expected 'var Name Type [default_value=X] [key=value ...]'");
				return false;
			}
			TSharedPtr<FJsonObject> Spec = MakeShared<FJsonObject>();
			Spec->SetStringField(TEXT("variable_name"), Unquote(Words[1]));
			Spec->SetStringField(TEXT("variable_type"), Unquote(Words[2]));
			if (!ParseKeyValues(Words, 3, *Spec))
			{
				return false;
			}
			// Short name of the option
			FString Container;
			if (Spec->TryGetStringField(TEXT("container"), Container))
			{
				Spec->RemoveField(TEXT("container"));
				Spec->SetStringField(TEXT("container_type"), Container);
			}
			for (const auto& Option : Spec->Values)
			{
				const TArray<FString> Known = { TEXT("variable_name"), TEXT("variable_type"), TEXT("default_value"), TEXT("container_type"), TEXT("category"), TEXT("tooltip"), TEXT("display_name"),
					TEXT("instance_editable"), TEXT("blueprint_read_only"), TEXT("save_game"), TEXT("replication"), TEXT("rep_notify_func"), TEXT("replication_condition") };
				if (!Known.Contains(FString(Option.Key)))
				{
					OutError = FString::Printf(TEXT("%s: unknown option '%s' of a variable. Options: %s"), *Where, *FString(Option.Key), *FString::Join(MakeArrayView(Known).RightChop(2), TEXT(", ")));
					return false;
				}
			}
			Variables.Add(MakeShared<FJsonValueObject>(Spec));
			continue;
		}
		if (Command == TEXT("delvar"))
		{
			for (int32 I = 1; I < Words.Num(); ++I)
			{
				VariableRemovals.Add(MakeShared<FJsonValueString>(Unquote(Words[I])));
			}
			continue;
		}
		if (Command == TEXT("func"))
		{
			TSharedPtr<FJsonObject> Spec = MakeShared<FJsonObject>();
			Spec->SetStringField(TEXT("function_name"), Unquote(Words[1]));
			if (!ParseKeyValues(Words, 2, *Spec))
			{
				return false;
			}
			// in=A:float,B:int and out=R:bool become the parameter arrays
			const TCHAR* Keys[] = { TEXT("in"), TEXT("out") };
			const TCHAR* Fields[] = { TEXT("inputs"), TEXT("outputs") };
			for (int32 Side = 0; Side < 2; ++Side)
			{
				FString List;
				if (!Spec->TryGetStringField(Keys[Side], List))
				{
					continue;
				}
				Spec->RemoveField(Keys[Side]);
				TArray<FString> Params;
				List.ParseIntoArray(Params, TEXT(","));
				TArray<TSharedPtr<FJsonValue>> Entries;
				for (const FString& Param : Params)
				{
					FString Name, Type;
					if (!Param.Split(TEXT(":"), &Name, &Type) || Name.IsEmpty() || Type.IsEmpty())
					{
						OutError = FString::Printf(TEXT("%s: parameter '%s' is not Name:Type"), *Where, *Param);
						return false;
					}
					TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
					Entry->SetStringField(TEXT("name"), Name);
					Entry->SetStringField(TEXT("type"), Type);
					Entries.Add(MakeShared<FJsonValueObject>(Entry));
				}
				Spec->SetArrayField(Fields[Side], Entries);
			}
			Functions.Add(MakeShared<FJsonValueObject>(Spec));
			continue;
		}
		if (Command == TEXT("comment"))
		{
			if (Words.Num() < 3)
			{
				OutError = Where + TEXT(": expected 'comment \"Text\" node1 node2 ...'");
				return false;
			}
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("text"), Unquote(Words[1]));
			TArray<TSharedPtr<FJsonValue>> Members;
			for (int32 I = 2; I < Words.Num(); ++I)
			{
				Members.Add(MakeShared<FJsonValueString>(Unquote(Words[I])));
			}
			Entry->SetArrayField(TEXT("nodes"), Members);
			Comments.Add(MakeShared<FJsonValueObject>(Entry));
			continue;
		}

		if (Line.StartsWith(TEXT("del ")))
		{
			for (const FString& Token : Tokenize(Line.Mid(4)))
			{
				Removals.Add(MakeShared<FJsonValueString>(Unquote(Token)));
			}
			continue;
		}

		if (Line.StartsWith(TEXT("cut ")))
		{
			const TArray<FString> Tokens = Tokenize(Line.Mid(4));
			if (Tokens.Num() < 1 || Tokens.Num() > 2)
			{
				OutError = Where + TEXT(": expected 'cut node.pin [other_node]'");
				return false;
			}
			FString NodeRef, PinName;
			ParseEndpoint(Tokens[0], TEXT(""), NodeRef, PinName);
			if (PinName.IsEmpty())
			{
				OutError = Where + TEXT(": cut needs a pin, as in node.pin");
				return false;
			}
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("node"), NodeRef);
			Entry->SetStringField(TEXT("pin"), PinName);
			if (Tokens.Num() == 2)
			{
				Entry->SetStringField(TEXT("target_node"), Unquote(Tokens[1]));
			}
			Disconnects.Add(MakeShared<FJsonValueObject>(Entry));
			continue;
		}

		// node.pin <- expression
		const int32 Feed = FindOutsideQuotes(Line, TEXT("<-"));
		if (Feed != INDEX_NONE)
		{
			FString NodeRef, PinName;
			ParseEndpoint(Line.Left(Feed), TEXT(""), NodeRef, PinName);
			if (PinName.IsEmpty())
			{
				OutError = Where + TEXT(": '<-' needs a pin on its left, as in node.pin <- value");
				return false;
			}
			if (AddBinding(Line.Mid(Feed + 2), NodeRef, PinName) || Blocks.IsUnchanged(Line.Mid(Feed + 2), NodeRef, PinName))
			{
				continue;
			}
			// A pin with spaces in its name, as 'id.Is Moving Fast'
			FString FromNode, FromPin, NotFound;
			TMap<FString, UEdGraphNode*> NoIds;
			ParseEndpoint(Line.Mid(Feed + 2), TEXT(""), FromNode, FromPin);
			if (Graph && FromPin.Contains(TEXT(" ")) && !Blocks.IsExpression(Line.Mid(Feed + 2)) && BPApplyDelta_ResolveNodeRef(FromNode, NoIds, const_cast<UEdGraph*>(Graph), NotFound))
			{
				TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("from"), FromNode);
				Entry->SetStringField(TEXT("from_pin"), FromPin);
				Entry->SetStringField(TEXT("to"), NodeRef);
				Entry->SetStringField(TEXT("to_pin"), PinName);
				Connections.Add(MakeShared<FJsonValueObject>(Entry));
				continue;
			}
			if (!Blocks.Assign(Line.Mid(Feed + 2), NodeRef, PinName, LineIdx + 1))
			{
				OutError = BlockError();
				return false;
			}
			continue;
		}

		// A chain: the first pin is an output, the last an input, a middle pin is the output it leaves by
		if (FindOutsideQuotes(Line, TEXT("->")) != INDEX_NONE)
		{
			TArray<FString> Parts;
			FString Rest = Line;
			for (int32 Arrow = FindOutsideQuotes(Rest, TEXT("->")); Arrow != INDEX_NONE; Arrow = FindOutsideQuotes(Rest, TEXT("->")))
			{
				Parts.Add(Rest.Left(Arrow));
				Rest.MidInline(Arrow + 2);
			}
			Parts.Add(Rest);
			for (int32 I = 0; I + 1 < Parts.Num(); ++I)
			{
				FString FromNode, FromPin, ToNode, ToPin, Unused;
				ParseEndpoint(Parts[I], TEXT("then"), FromNode, FromPin);
				if (I + 2 < Parts.Num())
				{
					ParseEndpoint(Parts[I + 1], TEXT("execute"), ToNode, Unused);
					ToPin = TEXT("execute");
				}
				else
				{
					ParseEndpoint(Parts[I + 1], TEXT("execute"), ToNode, ToPin);
				}
				if (FromNode.IsEmpty() || ToNode.IsEmpty())
				{
					OutError = Where + TEXT(": empty node in a '->' chain");
					return false;
				}
				TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("from"), FromNode);
				Entry->SetStringField(TEXT("from_pin"), FromPin);
				Entry->SetStringField(TEXT("to"), ToNode);
				Entry->SetStringField(TEXT("to_pin"), ToPin);
				Connections.Add(MakeShared<FJsonValueObject>(Entry));
			}
			continue;
		}

		const int32 Equals = FindOutsideQuotes(Line, TEXT("="));
		if (Equals == INDEX_NONE)
		{
			OutError = Where + TEXT(": expected 'id = Type ...', 'node.pin = value', 'a.pin -> b.pin', 'cut node.pin' or 'del node'");
			return false;
		}
		const FString Left = Line.Left(Equals).TrimStartAndEnd();
		const FString Right = Line.Mid(Equals + 1).TrimStartAndEnd();

		if (FindOutsideQuotes(Left, TEXT(".")) != INDEX_NONE)
		{
			FString NodeRef, PinName;
			ParseEndpoint(Left, TEXT(""), NodeRef, PinName);
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("node"), NodeRef);
			Entry->SetStringField(TEXT("pin"), PinName);
			Entry->SetStringField(TEXT("value"), Unquote(Right));
			PinDefaults.Add(MakeShared<FJsonValueObject>(Entry));
			continue;
		}

		TArray<FString> Tokens = Tokenize(Right);
		// Node kinds as bp_get_graph writes them: fn=Class.Func, get=Var@Class, {Branch}
		if (!Tokens.IsEmpty())
		{
			Tokens.Remove(TEXT("pure"));
			FString Kind, Member;
			if (Tokens[0].StartsWith(TEXT("{")) && Tokens[0].EndsWith(TEXT("}")))
			{
				Tokens[0].MidInline(1, Tokens[0].Len() - 2);
			}
			else if (Tokens[0].Split(TEXT("="), &Kind, &Member))
			{
				Tokens[0] = Member;
				if (Kind == TEXT("custom_event"))
				{
					Kind = TEXT("event");
				}
				if (Kind == TEXT("cast"))
				{
					Tokens.Insert(TEXT("Cast"), 0);
					Tokens[1] = TEXT("target_class=") + Member;
				}
				else if (Kind != TEXT("fn") && Kind != TEXT("macro"))
				{
					Tokens.Insert(Kind, 0);
				}
			}
		}
		if (Left.IsEmpty() || Left.Contains(TEXT(" ")) || Left.Contains(TEXT("\"")) || Tokens.IsEmpty())
		{
			OutError = Where + TEXT(": a new node is 'id = Type [key=value ...] [@x,y]' with a one word id");
			return false;
		}
		TSharedPtr<FJsonObject> Spec = MakeShared<FJsonObject>();
		Spec->SetStringField(TEXT("id"), Left);
		int32 First = 1;
		const FString& Type = Tokens[0];
		if ((Type == TEXT("get") || Type == TEXT("set")) && Tokens.Num() > 1)
		{
			FString Variable = Unquote(Tokens[1]);
			FString Owner;
			// Var@Class is a variable of another class
			if (Variable.Split(TEXT("@"), &Variable, &Owner))
			{
				Spec->SetStringField(TEXT("member_parent"), Owner);
			}
			Spec->SetStringField(TEXT("node_type"), Type == TEXT("get") ? TEXT("VariableGet") : TEXT("VariableSet"));
			Spec->SetStringField(TEXT("variable_name"), Variable);
			First = 2;
		}
		else if (Type == TEXT("parent") && Tokens.Num() > 1)
		{
			Spec->SetStringField(TEXT("node_type"), TEXT("CallParentFunction"));
			Spec->SetStringField(TEXT("function_name"), Unquote(Tokens[1]));
			First = 2;
		}
		else if (Type == TEXT("event") && Tokens.Num() > 1)
		{
			const FString Name = Unquote(Tokens[1]);
			FString Component, Delegate;
			if (Name.Split(TEXT("."), &Component, &Delegate))
			{
				Spec->SetStringField(TEXT("node_type"), TEXT("ComponentBoundEvent"));
				Spec->SetStringField(TEXT("component_name"), Component);
				Spec->SetStringField(TEXT("delegate_name"), Delegate);
			}
			else
			{
				Spec->SetStringField(TEXT("node_type"), TEXT("EventOverride"));
				Spec->SetStringField(TEXT("function_name"), Name);
			}
			First = 2;
		}
		else if (Type == TEXT("call") && Tokens.Num() > 1)
		{
			Spec->SetStringField(TEXT("node_type"), TEXT("CallFunction"));
			Spec->SetStringField(TEXT("function_name"), Unquote(Tokens[1]));
			First = 2;
		}
		else if (Type.Contains(TEXT(".")))
		{
			Spec->SetStringField(TEXT("node_type"), TEXT("CallFunction"));
			Spec->SetStringField(TEXT("function_name"), Type);
		}
		else
		{
			Spec->SetStringField(TEXT("node_type"), Type);
		}
		if (!ParseKeyValues(Tokens, First, *Spec))
		{
			return false;
		}
		// event Name in=A:float,B:int is a custom event with those parameters
		FString EventParams;
		if (Type == TEXT("event") && Spec->TryGetStringField(TEXT("in"), EventParams))
		{
			Spec->RemoveField(TEXT("in"));
			Spec->SetStringField(TEXT("node_type"), TEXT("CustomEvent"));
			Spec->SetStringField(TEXT("event_name"), Spec->GetStringField(TEXT("function_name")));
			TArray<FString> Params;
			EventParams.ParseIntoArray(Params, TEXT(","));
			TArray<TSharedPtr<FJsonValue>> Pins;
			for (const FString& Param : Params)
			{
				FString Name, PinType;
				if (!Param.Split(TEXT(":"), &Name, &PinType) || Name.IsEmpty() || PinType.IsEmpty())
				{
					OutError = FString::Printf(TEXT("%s: parameter '%s' is not Name:Type"), *Where, *Param);
					return false;
				}
				TSharedPtr<FJsonObject> Pin = MakeShared<FJsonObject>();
				Pin->SetStringField(TEXT("name"), Name);
				Pin->SetStringField(TEXT("type"), PinType);
				Pins.Add(MakeShared<FJsonValueObject>(Pin));
			}
			Spec->SetArrayField(TEXT("user_defined_pins"), Pins);
		}
		Nodes.Add(MakeShared<FJsonValueObject>(Spec));
		CurrentNode = Left;
	}

	// Events go first, so that calls of a new custom event have it to bind to
	const auto IsEvent = [](const TSharedPtr<FJsonValue>& Value)
	{
		FString Type;
		return Value->AsObject().IsValid() && Value->AsObject()->TryGetStringField(TEXT("node_type"), Type) && (Type == TEXT("EventOverride") || Type == TEXT("CustomEvent") || Type == TEXT("ComponentBoundEvent"));
	};
	Algo::StableSort(Nodes, [&IsEvent](const TSharedPtr<FJsonValue>& A, const TSharedPtr<FJsonValue>& B) { return IsEvent(A) && !IsEvent(B); });

	Ops.SetArrayField(TEXT("nodes"), Nodes);
	Ops.SetArrayField(TEXT("pin_defaults"), PinDefaults);
	if (!ClassDefaults.IsEmpty())
	{
		Ops.SetArrayField(TEXT("class_defaults"), ClassDefaults);
	}
	Ops.SetArrayField(TEXT("connections"), Connections);
	Ops.SetArrayField(TEXT("disconnect"), Disconnects);
	Ops.SetArrayField(TEXT("remove_nodes"), Removals);
	Ops.SetArrayField(TEXT("variables"), Variables);
	Ops.SetArrayField(TEXT("remove_variables"), VariableRemovals);
	Ops.SetArrayField(TEXT("functions"), Functions);
	Ops.SetArrayField(TEXT("comments"), Comments);
	return true;
}

#undef LOCTEXT_NAMESPACE
