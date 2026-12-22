// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTool_BlueprintDiff.h"
#include "Tools/ClaireonBlueprintGraphEditToolBase.h" // kBPCategory

#include "ClaireonBlueprintHelpers.h"
#include "ClaireonPathResolver.h"
#include "ClaireonLog.h"
#include "Tools/ClaireonDiffHelpers.h"
#include "DiffUtils.h"
#include "DiffResults.h"
#include "GraphDiffControl.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "K2Node_CallFunction.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "K2Node_IfThenElse.h"
#include "K2Node_ExecutionSequence.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_DynamicCast.h"
#include "K2Node_Knot.h"
#include "EdGraphNode_Comment.h"

// -- Local Helpers -------------------------------------------------------

namespace ClaireonTool_BlueprintDiff_Private
{

/** Collect all graphs from a Blueprint into a name->graph map. */
TMap<FString, UEdGraph*> CollectGraphs(const UBlueprint* Blueprint)
{
	TMap<FString, UEdGraph*> Result;
	if (!IsValid(Blueprint))
	{
		return Result;
	}

	auto AddGraphs = [&Result](const TArray<UEdGraph*>& Graphs)
	{
		for (UEdGraph* Graph : Graphs)
		{
			if (IsValid(Graph))
			{
				Result.Add(Graph->GetName(), Graph);
			}
		}
	};

	AddGraphs(Blueprint->UbergraphPages);
	AddGraphs(Blueprint->FunctionGraphs);
	AddGraphs(Blueprint->MacroGraphs);

	return Result;
}

/** Recursively build SCS hierarchy without UI widgets. */
void BuildSCSHierarchyRecursive(USCS_Node* Node, TArray<int32>& TreeAddress, TArray<FSCSResolvedIdentifier>& Out)
{
	if (!IsValid(Node))
	{
		return;
	}

	FSCSIdentifier Id;
	Id.Name = Node->GetVariableName();
	Id.TreeLocation = TreeAddress;

	FSCSResolvedIdentifier Resolved;
	Resolved.Identifier = Id;
	Resolved.Object = Node->ComponentTemplate;
	Out.Add(Resolved);

	const TArray<USCS_Node*>& Children = Node->GetChildNodes();
	for (int32 i = 0; i < Children.Num(); ++i)
	{
		TreeAddress.Push(i);
		BuildSCSHierarchyRecursive(Children[i], TreeAddress, Out);
		TreeAddress.Pop();
	}
}

/** Build the full SCS hierarchy for a Blueprint. */
TArray<FSCSResolvedIdentifier> BuildSCSHierarchy(const UBlueprint* Blueprint)
{
	TArray<FSCSResolvedIdentifier> Hierarchy;
	if (!IsValid(Blueprint) || !Blueprint->SimpleConstructionScript)
	{
		return Hierarchy;
	}

	const TArray<USCS_Node*>& RootNodes = Blueprint->SimpleConstructionScript->GetRootNodes();
	TArray<int32> TreeAddress;

	for (int32 i = 0; i < RootNodes.Num(); ++i)
	{
		TreeAddress.Reset();
		TreeAddress.Push(i);
		BuildSCSHierarchyRecursive(RootNodes[i], TreeAddress, Hierarchy);
	}

	return Hierarchy;
}

FString FormatEDiffCategory(EDiffType::Category Category)
{
	switch (Category)
	{
	case EDiffType::ADDITION:    return TEXT("Addition");
	case EDiffType::SUBTRACTION: return TEXT("Subtraction");
	case EDiffType::MODIFICATION: return TEXT("Modification");
	case EDiffType::MINOR:       return TEXT("Minor");
	default:                     return TEXT("Unknown");
	}
}

FString FormatTreeDiffType(ETreeDiffType::Type DiffType)
{
	switch (DiffType)
	{
	case ETreeDiffType::NODE_ADDED:            return TEXT("NodeAdded");
	case ETreeDiffType::NODE_REMOVED:          return TEXT("NodeRemoved");
	case ETreeDiffType::NODE_TYPE_CHANGED:     return TEXT("TypeChanged");
	case ETreeDiffType::NODE_PROPERTY_CHANGED: return TEXT("PropertyChanged");
	case ETreeDiffType::NODE_MOVED:            return TEXT("NodeMoved");
	case ETreeDiffType::NODE_CORRUPTED:        return TEXT("NodeCorrupted");
	case ETreeDiffType::NODE_FIXED:            return TEXT("NodeFixed");
	default:                                   return TEXT("Unknown");
	}
}

} // namespace ClaireonTool_BlueprintDiff_Private
using namespace ClaireonTool_BlueprintDiff_Private;

// -- Tool Interface ------------------------------------------------------

FString ClaireonTool_BlueprintDiff::GetCategory() const { return kBPCategory; }
FString ClaireonTool_BlueprintDiff::GetOperation() const { return TEXT("diff"); }

TArray<FString> ClaireonTool_BlueprintDiff::GetSearchKeywords() const
{
	return {TEXT("bp"), TEXT("blueprint"), TEXT("diff"), TEXT("compare"), TEXT("comparison"), TEXT("difference"), TEXT("git")};
}

FString ClaireonTool_BlueprintDiff::GetDescription() const
{
	return TEXT("Compare two Blueprints across graphs, CDO properties, and SCS components. Each side is an asset path "
		"plus an optional git revision, so editor state and commits can be mixed. Scope output with 'sections' "
		"(graphs, cdo, scs), 'resolution' (exists, summary, detailed), and 'property_filter'. "
		"Read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonTool_BlueprintDiff::GetInputSchema() const
{
	TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
	Schema->SetStringField(TEXT("type"), TEXT("object"));

	TSharedPtr<FJsonObject> Properties = MakeShared<FJsonObject>();

	// asset_path_a (required)
	TSharedPtr<FJsonObject> PathAProp = MakeShared<FJsonObject>();
	PathAProp->SetStringField(TEXT("type"), TEXT("string"));
	PathAProp->SetStringField(TEXT("description"), TEXT("Unreal content path for side A (e.g. /Game/Characters/BP_Hero)"));
	Properties->SetObjectField(TEXT("asset_path_a"), PathAProp);

	// revision_a (optional)
	TSharedPtr<FJsonObject> RevAProp = MakeShared<FJsonObject>();
	RevAProp->SetStringField(TEXT("type"), TEXT("string"));
	RevAProp->SetStringField(TEXT("description"), TEXT("Git revision for side A. If omitted, loads from current editor state."));
	Properties->SetObjectField(TEXT("revision_a"), RevAProp);

	// asset_path_b (optional)
	TSharedPtr<FJsonObject> PathBProp = MakeShared<FJsonObject>();
	PathBProp->SetStringField(TEXT("type"), TEXT("string"));
	PathBProp->SetStringField(TEXT("description"), TEXT("Unreal content path for side B. Defaults to asset_path_a if omitted."));
	Properties->SetObjectField(TEXT("asset_path_b"), PathBProp);

	// revision_b (optional)
	TSharedPtr<FJsonObject> RevBProp = MakeShared<FJsonObject>();
	RevBProp->SetStringField(TEXT("type"), TEXT("string"));
	RevBProp->SetStringField(TEXT("description"), TEXT("Git revision for side B. If omitted, loads from current editor state."));
	Properties->SetObjectField(TEXT("revision_b"), RevBProp);

	// resolution (optional)
	TSharedPtr<FJsonObject> ResProp = MakeShared<FJsonObject>();
	ResProp->SetStringField(TEXT("type"), TEXT("string"));
	ResProp->SetStringField(TEXT("description"), TEXT(
		"Output detail level. 'exists' and 'summary' return section counters plus a "
		"'differs' bool; 'detailed' additionally returns per-graph breakdowns with "
		"per-node change descriptions ('graphs' array), changed component names "
		"('scs.changed_components'), and changed CDO field names ('cdo.changed_fields'). "
		"Unknown values are an error. Default: summary."));
	{
		TArray<TSharedPtr<FJsonValue>> EnumValues;
		EnumValues.Add(MakeShared<FJsonValueString>(TEXT("exists")));
		EnumValues.Add(MakeShared<FJsonValueString>(TEXT("summary")));
		EnumValues.Add(MakeShared<FJsonValueString>(TEXT("detailed")));
		ResProp->SetArrayField(TEXT("enum"), EnumValues);
	}
	Properties->SetObjectField(TEXT("resolution"), ResProp);

	// sections (optional)
	TSharedPtr<FJsonObject> SectionsProp = MakeShared<FJsonObject>();
	SectionsProp->SetStringField(TEXT("type"), TEXT("array"));
	SectionsProp->SetStringField(TEXT("description"), TEXT(
		"Which sections to include: 'graphs', 'cdo', 'scs'. Unknown values and an "
		"empty array are errors (they would silently diff nothing). Default: all three."));
	{
		TSharedPtr<FJsonObject> ItemSchema = MakeShared<FJsonObject>();
		ItemSchema->SetStringField(TEXT("type"), TEXT("string"));
		TArray<TSharedPtr<FJsonValue>> ItemEnum;
		ItemEnum.Add(MakeShared<FJsonValueString>(TEXT("graphs")));
		ItemEnum.Add(MakeShared<FJsonValueString>(TEXT("cdo")));
		ItemEnum.Add(MakeShared<FJsonValueString>(TEXT("scs")));
		ItemSchema->SetArrayField(TEXT("enum"), ItemEnum);
		SectionsProp->SetObjectField(TEXT("items"), ItemSchema);
	}
	Properties->SetObjectField(TEXT("sections"), SectionsProp);

	// property_filter (optional)
	TSharedPtr<FJsonObject> FilterProp = MakeShared<FJsonObject>();
	FilterProp->SetStringField(TEXT("type"), TEXT("array"));
	FilterProp->SetStringField(TEXT("description"), TEXT(
		"Optional list of names restricting the 'cdo' section (CDO property names) and "
		"the 'scs' section (component variable names). Case-insensitive exact match. "
		"Errors if provided when neither 'cdo' nor 'scs' is among the diffed sections. "
		"Not applied to graph diffs."));
	{
		TSharedPtr<FJsonObject> ItemSchema = MakeShared<FJsonObject>();
		ItemSchema->SetStringField(TEXT("type"), TEXT("string"));
		FilterProp->SetObjectField(TEXT("items"), ItemSchema);
	}
	Properties->SetObjectField(TEXT("property_filter"), FilterProp);

	Schema->SetObjectField(TEXT("properties"), Properties);

	TArray<TSharedPtr<FJsonValue>> Required;
	Required.Add(MakeShared<FJsonValueString>(TEXT("asset_path_a")));
	Schema->SetArrayField(TEXT("required"), Required);

	return Schema;
}

IClaireonTool::FToolResult ClaireonTool_BlueprintDiff::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString PathA;
	if (!Arguments->TryGetStringField(TEXT("asset_path_a"), PathA) || PathA.IsEmpty())
	{
		return MakeErrorResult(TEXT("Missing required field: asset_path_a"));
	}

	auto ResolveResult = ClaireonPathResolver::Resolve(PathA);
	if (!ResolveResult.bSuccess)
	{
		return MakeErrorResult(ResolveResult.Error);
	}
	PathA = ResolveResult.ResolvedPath.Path;

	FString PathB = PathA;
	Arguments->TryGetStringField(TEXT("asset_path_b"), PathB);

	FString RevisionA;
	FString RevisionB;
	Arguments->TryGetStringField(TEXT("revision_a"), RevisionA);
	Arguments->TryGetStringField(TEXT("revision_b"), RevisionB);

	FString ParamError;
	if (!ClaireonDiffHelpers::ValidateDiffParameters(PathA, RevisionA, PathB, RevisionB, ParamError))
	{
		return MakeErrorResult(ParamError);
	}

	FString ResolutionStr = TEXT("summary");
	Arguments->TryGetStringField(TEXT("resolution"), ResolutionStr);
	ClaireonDiffHelpers::EDiffResolution Resolution;
	FString ResError;
	if (!ClaireonDiffHelpers::ParseResolution(ResolutionStr, Resolution, ResError))
	{
		return MakeErrorResult(ResError);
	}

	// Section filter. Unknown or empty selections are hard errors: silently
	// diffing nothing would produce a false "no differences" verdict.
	bool bDiffGraphs = true;
	bool bDiffCDO = true;
	bool bDiffSCS = true;
	bool bSectionsExplicit = false;
	if (Arguments->HasField(TEXT("sections")))
	{
		const TArray<TSharedPtr<FJsonValue>>* SectionsArray = nullptr;
		if (!Arguments->TryGetArrayField(TEXT("sections"), SectionsArray) || !SectionsArray)
		{
			return MakeErrorResult(TEXT("'sections' must be an array of strings. Valid sections: 'graphs', 'cdo', 'scs'."));
		}
		if (SectionsArray->Num() == 0)
		{
			return MakeErrorResult(TEXT("'sections' is empty: nothing would be diffed. Specify at least one of 'graphs', 'cdo', 'scs', or omit the field to diff all three."));
		}
		bSectionsExplicit = true;
		bDiffGraphs = bDiffCDO = bDiffSCS = false;
		for (const TSharedPtr<FJsonValue>& Val : *SectionsArray)
		{
			FString Sec;
			if (!Val.IsValid() || !Val->TryGetString(Sec))
			{
				return MakeErrorResult(TEXT("'sections' entries must be strings. Valid sections: 'graphs', 'cdo', 'scs'."));
			}
			if (Sec == TEXT("graphs")) bDiffGraphs = true;
			else if (Sec == TEXT("cdo")) bDiffCDO = true;
			else if (Sec == TEXT("scs")) bDiffSCS = true;
			else
			{
				return MakeErrorResult(FString::Printf(
					TEXT("Unknown section '%s'. Valid sections: 'graphs', 'cdo', 'scs'."), *Sec));
			}
		}
	}

	// property_filter restricts the cdo (property names) and scs (component
	// variable names) sections. Names are matched case-insensitively. It is an
	// error to supply it when neither filterable section is selected -- the
	// parameter would otherwise be silently dead.
	TSet<FString> PropertyFilter;
	if (Arguments->HasField(TEXT("property_filter")))
	{
		const TArray<TSharedPtr<FJsonValue>>* FilterArray = nullptr;
		if (!Arguments->TryGetArrayField(TEXT("property_filter"), FilterArray) || !FilterArray)
		{
			return MakeErrorResult(TEXT("'property_filter' must be an array of property/component name strings."));
		}
		for (const TSharedPtr<FJsonValue>& Val : *FilterArray)
		{
			FString FilterName;
			if (!Val.IsValid() || !Val->TryGetString(FilterName) || FilterName.IsEmpty())
			{
				return MakeErrorResult(TEXT("'property_filter' entries must be non-empty strings."));
			}
			PropertyFilter.Add(FilterName.ToLower());
		}
		if (PropertyFilter.Num() > 0 && !bDiffCDO && !bDiffSCS)
		{
			return MakeErrorResult(TEXT("'property_filter' only applies to the 'cdo' and 'scs' sections, but neither is selected in 'sections'."));
		}
	}

	// Resolve both sides
	FString ValidationError;
	ClaireonDiffHelpers::FResolvedDiffSide SideA = ClaireonDiffHelpers::ResolveDiffSide(PathA, RevisionA, ValidationError);
	if (!SideA.IsValid())
	{
		return MakeErrorResult(FString::Printf(TEXT("Failed to resolve side A: %s"), *ValidationError));
	}
	ClaireonDiffHelpers::FScopedTempFile TempA(SideA.TempFilePath);

	ClaireonDiffHelpers::FResolvedDiffSide SideB = ClaireonDiffHelpers::ResolveDiffSide(PathB, RevisionB, ValidationError);
	if (!SideB.IsValid())
	{
		return MakeErrorResult(FString::Printf(TEXT("Failed to resolve side B: %s"), *ValidationError));
	}
	ClaireonDiffHelpers::FScopedTempFile TempB(SideB.TempFilePath);

	const UBlueprint* BPA = Cast<UBlueprint>(SideA.Object);
	const UBlueprint* BPB = Cast<UBlueprint>(SideB.Object);

	if (!IsValid(BPA) || !IsValid(BPB))
	{
		return MakeErrorResult(TEXT("One or both assets are not Blueprints"));
	}

	int32 NodesAdded = 0;
	int32 NodesRemoved = 0;
	int32 NodesChanged = 0;
	int32 ConnectionsChanged = 0;
	int32 GraphsAdded = 0;
	int32 GraphsRemoved = 0;
	int32 SCSComponentsAdded = 0;
	int32 SCSComponentsRemoved = 0;
	int32 SCSComponentsChanged = 0;
	int32 CDOFieldsChanged = 0;
	bool bCDOAvailable = true;

	const bool bDetailed = (Resolution == ClaireonDiffHelpers::EDiffResolution::Detailed);
	TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("path"), PathA);

	// Graph diff
	if (bDiffGraphs)
	{
		TMap<FString, UEdGraph*> GraphsA = CollectGraphs(BPA);
		TMap<FString, UEdGraph*> GraphsB = CollectGraphs(BPB);

		TArray<TSharedPtr<FJsonValue>> PerGraphArray;

		for (const auto& PairA : GraphsA)
		{
			UEdGraph** GraphBPtr = GraphsB.Find(PairA.Key);
			if (!GraphBPtr)
			{
				// A graph missing on side B removes every node it contained, so
				// the counters agree with the equivalent in-place node deletions.
				const int32 RemovedNodeCount = PairA.Value ? PairA.Value->Nodes.Num() : 0;
				NodesRemoved += RemovedNodeCount;
				GraphsRemoved++;
				if (bDetailed)
				{
					TSharedPtr<FJsonObject> GraphEntry = MakeShared<FJsonObject>();
					GraphEntry->SetStringField(TEXT("graph"), PairA.Key);
					GraphEntry->SetStringField(TEXT("status"), TEXT("removed"));
					GraphEntry->SetNumberField(TEXT("node_count"), RemovedNodeCount);
					PerGraphArray.Add(MakeShared<FJsonValueObject>(GraphEntry));
				}
				continue;
			}

			TArray<FGraphDiffControl::FNodeMatch> NodeMatches;
			TArray<FDiffSingleResult> DiffResults;
			FGraphDiffControl::DiffGraphs(PairA.Value, *GraphBPtr, DiffResults);

			int32 GraphAdded = 0, GraphRemoved = 0, GraphChanged = 0, GraphConnections = 0;
			for (const FDiffSingleResult& Diff : DiffResults)
			{
				switch (Diff.Category)
				{
				case EDiffType::ADDITION:    GraphAdded++; break;
				case EDiffType::SUBTRACTION: GraphRemoved++; break;
				case EDiffType::MODIFICATION: GraphChanged++; break;
				default: GraphConnections++; break;
				}
			}
			NodesAdded += GraphAdded;
			NodesRemoved += GraphRemoved;
			NodesChanged += GraphChanged;
			ConnectionsChanged += GraphConnections;

			if (bDetailed && (GraphAdded || GraphRemoved || GraphChanged || GraphConnections))
			{
				TSharedPtr<FJsonObject> GraphEntry = MakeShared<FJsonObject>();
				GraphEntry->SetStringField(TEXT("graph"), PairA.Key);
				GraphEntry->SetNumberField(TEXT("nodes_added"), GraphAdded);
				GraphEntry->SetNumberField(TEXT("nodes_removed"), GraphRemoved);
				GraphEntry->SetNumberField(TEXT("nodes_changed"), GraphChanged);
				GraphEntry->SetNumberField(TEXT("connections_changed"), GraphConnections);

				// Per-node change list: one entry per underlying diff result.
				TArray<TSharedPtr<FJsonValue>> ChangeList;
				for (const FDiffSingleResult& Diff : DiffResults)
				{
					TSharedPtr<FJsonObject> ChangeObj = MakeShared<FJsonObject>();
					ChangeObj->SetStringField(TEXT("category"), FormatEDiffCategory(Diff.Category));
					ChangeObj->SetStringField(TEXT("description"), Diff.DisplayString.ToString());
					if (IsValid(Diff.Node1))
					{
						ChangeObj->SetStringField(TEXT("node_guid"),
							Diff.Node1->NodeGuid.ToString(EGuidFormats::DigitsWithHyphens));
					}
					ChangeList.Add(MakeShared<FJsonValueObject>(ChangeObj));
				}
				GraphEntry->SetArrayField(TEXT("changes"), ChangeList);
				PerGraphArray.Add(MakeShared<FJsonValueObject>(GraphEntry));
			}
		}

		// Count graphs only in B (added). A whole-graph addition adds every node
		// the graph contains, so counts agree with the equivalent in-place edits.
		for (const auto& PairB : GraphsB)
		{
			if (!GraphsA.Contains(PairB.Key))
			{
				const int32 AddedNodeCount = PairB.Value ? PairB.Value->Nodes.Num() : 0;
				NodesAdded += AddedNodeCount;
				GraphsAdded++;
				if (bDetailed)
				{
					TSharedPtr<FJsonObject> GraphEntry = MakeShared<FJsonObject>();
					GraphEntry->SetStringField(TEXT("graph"), PairB.Key);
					GraphEntry->SetStringField(TEXT("status"), TEXT("added"));
					GraphEntry->SetNumberField(TEXT("node_count"), AddedNodeCount);
					PerGraphArray.Add(MakeShared<FJsonValueObject>(GraphEntry));
				}
			}
		}

		if (bDetailed)
		{
			Data->SetArrayField(TEXT("graphs"), PerGraphArray);
		}
	}

	// SCS diff: compare declared component hierarchies by variable name.
	if (bDiffSCS)
	{
		struct FSCSEntry { FString ClassName; FString ParentName; };
		auto CollectSCS = [](const UBlueprint* BP) -> TMap<FString, FSCSEntry>
		{
			TMap<FString, FSCSEntry> Result;
			if (!BP->SimpleConstructionScript)
			{
				return Result;
			}
			for (USCS_Node* Node : BP->SimpleConstructionScript->GetAllNodes())
			{
				if (!IsValid(Node)) continue;
				FSCSEntry Entry;
				Entry.ClassName = Node->ComponentClass ? Node->ComponentClass->GetName() : FString();
				for (USCS_Node* Candidate : BP->SimpleConstructionScript->GetAllNodes())
				{
					if (IsValid(Candidate) && Candidate->GetChildNodes().Contains(Node))
					{
						Entry.ParentName = Candidate->GetVariableName().ToString();
						break;
					}
				}
				Result.Add(Node->GetVariableName().ToString(), Entry);
			}
			return Result;
		};

		const TMap<FString, FSCSEntry> ComponentsA = CollectSCS(BPA);
		const TMap<FString, FSCSEntry> ComponentsB = CollectSCS(BPB);

		TArray<TSharedPtr<FJsonValue>> ChangedList;
		for (const auto& PairA : ComponentsA)
		{
			if (PropertyFilter.Num() > 0 && !PropertyFilter.Contains(PairA.Key.ToLower()))
			{
				continue;
			}
			const FSCSEntry* EntryB = ComponentsB.Find(PairA.Key);
			if (!EntryB)
			{
				SCSComponentsRemoved++;
				if (bDetailed) ChangedList.Add(MakeShared<FJsonValueString>(PairA.Key + TEXT(" (removed)")));
			}
			else if (EntryB->ClassName != PairA.Value.ClassName || EntryB->ParentName != PairA.Value.ParentName)
			{
				SCSComponentsChanged++;
				if (bDetailed) ChangedList.Add(MakeShared<FJsonValueString>(PairA.Key + TEXT(" (changed)")));
			}
		}
		for (const auto& PairB : ComponentsB)
		{
			if (PropertyFilter.Num() > 0 && !PropertyFilter.Contains(PairB.Key.ToLower()))
			{
				continue;
			}
			if (!ComponentsA.Contains(PairB.Key))
			{
				SCSComponentsAdded++;
				if (bDetailed) ChangedList.Add(MakeShared<FJsonValueString>(PairB.Key + TEXT(" (added)")));
			}
		}

		TSharedPtr<FJsonObject> SCSObj = MakeShared<FJsonObject>();
		SCSObj->SetNumberField(TEXT("components_added"), SCSComponentsAdded);
		SCSObj->SetNumberField(TEXT("components_removed"), SCSComponentsRemoved);
		SCSObj->SetNumberField(TEXT("components_changed"), SCSComponentsChanged);
		if (bDetailed)
		{
			SCSObj->SetArrayField(TEXT("changed_components"), ChangedList);
		}
		Data->SetObjectField(TEXT("scs"), SCSObj);
	}

	// CDO diff: compare same-named property values (text export form) between the
	// two default objects. Properties present on only one side count as changed.
	if (bDiffCDO)
	{
		TArray<TSharedPtr<FJsonValue>> ChangedFields;

		UObject* CdoA = IsValid((BPA->GeneratedClass)) ? BPA->GeneratedClass->GetDefaultObject() : nullptr;
		UObject* CdoB = IsValid((BPB->GeneratedClass)) ? BPB->GeneratedClass->GetDefaultObject() : nullptr;
		if (!IsValid(CdoA) || !IsValid(CdoB))
		{
			// Fail loudly: a CDO diff that could not run must never read as
			// "0 fields changed".
			const FString CdoUnavailable = FString::Printf(
				TEXT("cdo diff requested but side %s has no compiled GeneratedClass default object (compile the Blueprint first)."),
				!IsValid(CdoA) ? TEXT("A") : TEXT("B"));
			if (bSectionsExplicit)
			{
				return MakeErrorResult(CdoUnavailable);
			}
			bCDOAvailable = false;
			TSharedPtr<FJsonObject> CDOObj = MakeShared<FJsonObject>();
			CDOObj->SetBoolField(TEXT("available"), false);
			CDOObj->SetStringField(TEXT("reason"), CdoUnavailable);
			Data->SetObjectField(TEXT("cdo"), CDOObj);
		}
		else
		{
			for (TFieldIterator<FProperty> PropIt(CdoA->GetClass()); PropIt; ++PropIt)
			{
				FProperty* PropA = *PropIt;
				if (!PropA || PropA->HasAnyPropertyFlags(CPF_Transient | CPF_DuplicateTransient | CPF_NonPIEDuplicateTransient))
				{
					continue;
				}
				if (PropertyFilter.Num() > 0 && !PropertyFilter.Contains(PropA->GetName().ToLower()))
				{
					continue;
				}
				FProperty* PropB = CdoB->GetClass()->FindPropertyByName(PropA->GetFName());
				if (!PropB || PropB->GetClass() != PropA->GetClass())
				{
					CDOFieldsChanged++;
					if (bDetailed) ChangedFields.Add(MakeShared<FJsonValueString>(PropA->GetName() + TEXT(" (missing or retyped)")));
					continue;
				}
				FString ValueA, ValueB;
				PropA->ExportTextItem_Direct(ValueA, PropA->ContainerPtrToValuePtr<void>(CdoA), nullptr, CdoA, PPF_None);
				PropB->ExportTextItem_Direct(ValueB, PropB->ContainerPtrToValuePtr<void>(CdoB), nullptr, CdoB, PPF_None);
				if (ValueA != ValueB)
				{
					CDOFieldsChanged++;
					if (bDetailed) ChangedFields.Add(MakeShared<FJsonValueString>(PropA->GetName()));
				}
			}

			TSharedPtr<FJsonObject> CDOObj = MakeShared<FJsonObject>();
			CDOObj->SetBoolField(TEXT("available"), true);
			CDOObj->SetNumberField(TEXT("fields_changed"), CDOFieldsChanged);
			if (bDetailed)
			{
				CDOObj->SetArrayField(TEXT("changed_fields"), ChangedFields);
			}
			Data->SetObjectField(TEXT("cdo"), CDOObj);
		}
	}

	Data->SetNumberField(TEXT("nodes_added"), NodesAdded);
	Data->SetNumberField(TEXT("nodes_removed"), NodesRemoved);
	Data->SetNumberField(TEXT("nodes_changed"), NodesChanged);
	Data->SetNumberField(TEXT("connections_changed"), ConnectionsChanged);
	if (bDiffGraphs)
	{
		Data->SetNumberField(TEXT("graphs_added"), GraphsAdded);
		Data->SetNumberField(TEXT("graphs_removed"), GraphsRemoved);
	}

	// Convenience verdict across every section that actually ran. Note: when a
	// property_filter is set this only reflects the filtered scope.
	const bool bDiffers =
		(NodesAdded + NodesRemoved + NodesChanged + ConnectionsChanged +
		 GraphsAdded + GraphsRemoved +
		 SCSComponentsAdded + SCSComponentsRemoved + SCSComponentsChanged +
		 CDOFieldsChanged) > 0;
	Data->SetBoolField(TEXT("differs"), bDiffers);

	// Summary reflects only the sections that were diffed so a cdo/scs-only run
	// never claims "0 nodes" as the whole verdict.
	TArray<FString> SummaryParts;
	if (bDiffGraphs)
	{
		FString GraphsPart = FString::Printf(TEXT("%d nodes added, %d removed, %d changed"),
			NodesAdded, NodesRemoved, NodesChanged);
		if (GraphsAdded > 0 || GraphsRemoved > 0)
		{
			GraphsPart += FString::Printf(TEXT(" (%d graphs added, %d graphs removed)"),
				GraphsAdded, GraphsRemoved);
		}
		SummaryParts.Add(GraphsPart);
	}
	if (bDiffSCS)
	{
		SummaryParts.Add(FString::Printf(TEXT("scs: %d components added, %d removed, %d changed"),
			SCSComponentsAdded, SCSComponentsRemoved, SCSComponentsChanged));
	}
	if (bDiffCDO)
	{
		SummaryParts.Add(bCDOAvailable
			? FString::Printf(TEXT("cdo: %d fields changed"), CDOFieldsChanged)
			: FString(TEXT("cdo: unavailable (no compiled CDO)")));
	}
	const FString Summary = FString::Printf(TEXT("BP diff: %s"), *FString::Join(SummaryParts, TEXT("; ")));

	return MakeSuccessResult(Data, Summary);
}
