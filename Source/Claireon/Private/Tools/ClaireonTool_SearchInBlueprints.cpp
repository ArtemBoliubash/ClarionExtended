// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTool_SearchInBlueprints.h"
#include "Tools/ClaireonBlueprintGraphEditToolBase.h" // kBPCategory
#include "ClaireonLog.h"
#include "ClaireonSettings.h"
#include "FindInBlueprintManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"
#include "Templates/Function.h"
#include "Async/TaskGraphInterfaces.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Blueprint/BlueprintSupport.h"
#include "Engine/Blueprint.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_FunctionEntry.h"
#include "LevelSequence.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "Algo/AllOf.h"
#include "Algo/StableSort.h"

#include <atomic>

// ---------------------------------------------------------------------------
// ClaireonSearchWait -- testable wait/guard helpers for bp_search.
//
// External linkage on purpose: ClaireonSearchTimeoutContractTests.cpp
// (Private/Tests/) and ClaireonTool_SearchInBlueprintsIndexStatus.cpp
// re-declare these signatures instead of including a header. Keep the
// declarations in those files in sync with the definitions here.
// ---------------------------------------------------------------------------
namespace ClaireonSearchWait
{

// File-scope state. bp_search executes on the game thread (the MCP server
// marshals Execute there), but the flags are atomic so a guard probe from
// another thread can never race.
static std::atomic<bool> GClaireonSearchInFlight{ false };
static std::atomic<bool> GClaireonAnySearchCompletedThisSession{ false };

// Timed-out FStreamSearch workers that did not drain within the grace period
// are parked here (game thread only) so their destructor does not block on a
// still-running thread. Pruned at the start of the next bp_search call.
static TArray<TSharedPtr<FStreamSearch>> GClaireonOrphanedStreamSearches;


/**
 * Core wait loop for bp_search, extracted so it can be unit-tested with an
 * injected clock and search stub (no engine FiB machinery required).
 *
 * Contract:
 * - The timeout is a HARD bound on simulated/observed time: there is exactly
 *   one wait cycle and never a hidden retry.
 * - On expiry, StopAndDrain is invoked exactly once BEFORE returning false.
 * - PumpIndexing runs once per poll iteration so deferred FiB indexing (which
 *   only advances in FFindInBlueprintSearchManager's game-thread Tick) can
 *   make progress while the game thread is otherwise blocked here.
 *
 * @return true if IsComplete() became true before the timeout expired.
 */
bool WaitForSearchWithHardTimeout(
	double TimeoutSeconds,
	const TFunction<bool()>& IsComplete,
	const TFunction<double()>& GetTimeSeconds,
	const TFunction<void()>& PumpIndexing,
	const TFunction<void()>& Yield,
	const TFunction<void()>& StopAndDrain,
	double& OutElapsedSeconds)
{
	check(IsComplete);
	check(GetTimeSeconds);

	const double StartSeconds = GetTimeSeconds();
	while (!IsComplete())
	{
		const double ElapsedSeconds = GetTimeSeconds() - StartSeconds;
		if (ElapsedSeconds >= TimeoutSeconds)
		{
			if (StopAndDrain)
			{
				StopAndDrain();
			}
			OutElapsedSeconds = ElapsedSeconds;
			return false;
		}

		if (PumpIndexing)
		{
			PumpIndexing();
		}
		if (Yield)
		{
			Yield();
		}
	}

	OutElapsedSeconds = GetTimeSeconds() - StartSeconds;
	return true;
}

/** Attempts to mark a bp_search as in flight. Returns false if one already is. */
bool TryAcquireSearchInFlightGuard()
{
	bool bExpected = false;
	return GClaireonSearchInFlight.compare_exchange_strong(bExpected, true);
}

/** Releases the in-flight guard taken by TryAcquireSearchInFlightGuard(). */
void ReleaseSearchInFlightGuard()
{
	GClaireonSearchInFlight.store(false);
}

/** Returns true while a bp_search is in flight. */
bool IsSearchInFlight()
{
	return GClaireonSearchInFlight.load();
}

/** Records that a stream search ran to completion this editor session. */
void MarkSearchCompletedThisSession()
{
	GClaireonAnySearchCompletedThisSession.store(true);
}

/**
 * True once any bp_search stream search has completed this editor session.
 * Read by bp_search_index_status: until this is true, the first search may
 * still trigger the FiB manager's deferred full-corpus indexing pass, whose
 * backlog is not observable through any public engine API.
 */
bool HasAnySearchCompletedThisSession()
{
	return GClaireonAnySearchCompletedThisSession.load();
}

/** Test seam: clears the session-completion marker. */
void ResetSearchCompletedThisSessionForTests()
{
	GClaireonAnySearchCompletedThisSession.store(false);
}

/** Drops parked timed-out searches whose worker threads have since finished. */
static void ClaireonSearchWait_PruneOrphanedSearches()
{
	GClaireonOrphanedStreamSearches.RemoveAll([](const TSharedPtr<FStreamSearch>& Search)
	{
		return !Search.IsValid() || Search->IsComplete();
	});
}

/** Parks a stopped-but-not-yet-drained search for deferred cleanup. */
static void ClaireonSearchWait_ParkOrphanedSearch(TSharedPtr<FStreamSearch> Search)
{
	GClaireonOrphanedStreamSearches.Add(MoveTemp(Search));
}

} // namespace ClaireonSearchWait

FString ClaireonTool_SearchInBlueprints::GetCategory() const { return kBPCategory; }
FString ClaireonTool_SearchInBlueprints::GetOperation() const { return TEXT("search"); }

TArray<FString> ClaireonTool_SearchInBlueprints::GetSearchKeywords() const
{
	return {TEXT("bp"), TEXT("blueprint"), TEXT("search"), TEXT("find"), TEXT("find_in_blueprints"), TEXT("query"), TEXT("nodes"), TEXT("pins")};
}

FString ClaireonTool_SearchInBlueprints::GetDescription() const
{
    return TEXT("Search within Blueprint content (nodes, pins, values, comments, variables, components). Plain text is fast: the search data saved in each asset names the Blueprints holding every word, only those are opened and searched, loaded ones with unsaved edits too. Expression syntax (Nodes(\"Name\"), Pins(\"Name\"), AND/OR/NOT), filter functions/macros/properties or engine=true use the slower editor Find in Blueprints. Read-only, non-session.");
}

TSharedPtr<FJsonObject> ClaireonTool_SearchInBlueprints::GetInputSchema() const
{
	TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
	Schema->SetStringField(TEXT("type"), TEXT("object"));

	TSharedPtr<FJsonObject> Properties = MakeShared<FJsonObject>();

	// query - required
	TSharedPtr<FJsonObject> QueryProp = MakeShared<FJsonObject>();
	QueryProp->SetStringField(TEXT("type"), TEXT("string"));
	QueryProp->SetStringField(TEXT("description"), TEXT("Search term. Plain words must all be in one name or value, ignoring case, \"quoted text\" as one phrase. Expression syntax: Nodes(\"Name\"), Pins(\"Name\"), AND/OR/NOT."));
	Properties->SetObjectField(TEXT("query"), QueryProp);

	// path_filter - optional
	TSharedPtr<FJsonObject> PathProp = MakeShared<FJsonObject>();
	PathProp->SetStringField(TEXT("type"), TEXT("string"));
	PathProp->SetStringField(TEXT("description"), TEXT("Filter results to blueprints whose path contains this substring (case-insensitive). E.g. /Game/Characters"));
	Properties->SetObjectField(TEXT("path_filter"), PathProp);

	// filter - optional enum
	TSharedPtr<FJsonObject> FilterProp = MakeShared<FJsonObject>();
	FilterProp->SetStringField(TEXT("type"), TEXT("string"));
	FilterProp->SetStringField(TEXT("description"), TEXT("Limit result types: all (default), nodes, pins, graphs, variables, components, or functions, macros, properties through the editor search"));
	TArray<TSharedPtr<FJsonValue>> FilterEnum;
	FilterEnum.Add(MakeShared<FJsonValueString>(TEXT("all")));
	FilterEnum.Add(MakeShared<FJsonValueString>(TEXT("nodes")));
	FilterEnum.Add(MakeShared<FJsonValueString>(TEXT("pins")));
	FilterEnum.Add(MakeShared<FJsonValueString>(TEXT("graphs")));
	FilterEnum.Add(MakeShared<FJsonValueString>(TEXT("functions")));
	FilterEnum.Add(MakeShared<FJsonValueString>(TEXT("macros")));
	FilterEnum.Add(MakeShared<FJsonValueString>(TEXT("properties")));
	FilterEnum.Add(MakeShared<FJsonValueString>(TEXT("variables")));
	FilterEnum.Add(MakeShared<FJsonValueString>(TEXT("components")));
	FilterProp->SetArrayField(TEXT("enum"), FilterEnum);
	Properties->SetObjectField(TEXT("filter"), FilterProp);

	// max_results - optional
	TSharedPtr<FJsonObject> MaxProp = MakeShared<FJsonObject>();
	MaxProp->SetStringField(TEXT("type"), TEXT("integer"));
	MaxProp->SetStringField(TEXT("description"), TEXT("Maximum number of matching blueprints to return (default: 50, max: 200)"));
	Properties->SetObjectField(TEXT("max_results"), MaxProp);

	// timeout - optional per-call override
	TSharedPtr<FJsonObject> TimeoutProp = MakeShared<FJsonObject>();
	TimeoutProp->SetStringField(TEXT("type"), TEXT("number"));
	TimeoutProp->SetStringField(TEXT("description"), TEXT("Search timeout in seconds (default from settings, typically 60, the first search of a session builds the index). On expiry the search is stopped and an error returned."));
	Properties->SetObjectField(TEXT("timeout"), TimeoutProp);

	TSharedPtr<FJsonObject> AssetsOnlyProp = MakeShared<FJsonObject>();
	AssetsOnlyProp->SetStringField(TEXT("type"), TEXT("boolean"));
	AssetsOnlyProp->SetStringField(TEXT("description"),
		TEXT("Fast: only which Blueprints contain the text (ignoring case) and how often, read from the search data saved in each asset, about a second for the whole project. Unsaved edits are not seen, filter is ignored."));
	Properties->SetObjectField(TEXT("assets_only"), AssetsOnlyProp);

	TSharedPtr<FJsonObject> AssetPathProp = MakeShared<FJsonObject>();
	AssetPathProp->SetStringField(TEXT("type"), TEXT("string"));
	AssetPathProp->SetStringField(TEXT("description"), TEXT("Search only this Blueprint."));
	Properties->SetObjectField(TEXT("asset_path"), AssetPathProp);

	TSharedPtr<FJsonObject> EngineProp = MakeShared<FJsonObject>();
	EngineProp->SetStringField(TEXT("type"), TEXT("boolean"));
	EngineProp->SetStringField(TEXT("description"), TEXT("Use the editor Find in Blueprints: every indexed field, but the first search of a session takes about half a minute."));
	Properties->SetObjectField(TEXT("engine"), EngineProp);

	Schema->SetObjectField(TEXT("properties"), Properties);

	TArray<TSharedPtr<FJsonValue>> Required;
	Required.Add(MakeShared<FJsonValueString>(TEXT("query")));
	Schema->SetArrayField(TEXT("required"), Required);

	return Schema;
}

IClaireonTool::FToolResult ClaireonTool_SearchInBlueprints::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	// Validate query
	if (!Arguments->HasField(TEXT("query")))
	{
		return MakeErrorResult(TEXT("Missing required parameter: query"));
	}

	FString Query = Arguments->GetStringField(TEXT("query"));
	if (Query.IsEmpty())
	{
		return MakeErrorResult(TEXT("Query must not be empty"));
	}

	// Optional parameters
	FString PathFilter;
	if (Arguments->HasField(TEXT("path_filter")))
	{
		PathFilter = Arguments->GetStringField(TEXT("path_filter"));
	}

	ESearchQueryFilter SearchFilter = ESearchQueryFilter::AllFilter;
	FString FilterStr = TEXT("all");
	Arguments->TryGetStringField(TEXT("filter"), FilterStr);
	FilterStr = FilterStr.IsEmpty() ? TEXT("all") : FilterStr.ToLower();
	if (!ParseFilterString(FilterStr, SearchFilter))
	{
		return MakeErrorResult(FString::Printf(TEXT("Invalid filter value: %s"), *FilterStr));
	}

	int32 MaxResults = 50;
	if (Arguments->HasField(TEXT("max_results")))
	{
		MaxResults = FMath::Clamp(static_cast<int32>(Arguments->GetNumberField(TEXT("max_results"))), 1, 200);
	}

	bool bAssetsOnly = false;
	Arguments->TryGetBoolField(TEXT("assets_only"), bAssetsOnly);
	if (bAssetsOnly)
	{
		const FString LowerQuery = Query.ToLower();
		TArray<FAssetData> Assets;
		IAssetRegistry::GetChecked().GetAssetsByClass(UBlueprint::StaticClass()->GetClassPathName(), Assets, /*bSearchSubClasses=*/true);
		TArray<TSharedPtr<FJsonValue>> Found;
		int32 TotalAssets = 0;
		for (const FAssetData& Asset : Assets)
		{
			const FString Path = Asset.PackageName.ToString();
			FString Encoded;
			if ((!PathFilter.IsEmpty() && !Path.Contains(PathFilter, ESearchCase::IgnoreCase))
				|| !Asset.GetTagValue(FBlueprintTags::FindInBlueprintsData, Encoded))
			{
				continue;
			}
			const int32 Matches = CountShiftedMatches(Encoded, LowerQuery);
			if (Matches == 0)
			{
				continue;
			}
			++TotalAssets;
			if (Found.Num() < MaxResults)
			{
				TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("path"), Path);
				Entry->SetNumberField(TEXT("matches"), Matches);
				Found.Add(MakeShared<FJsonValueObject>(Entry));
			}
		}
		TSharedPtr<FJsonObject> AssetsData = MakeShared<FJsonObject>();
		AssetsData->SetStringField(TEXT("query"), Query);
		AssetsData->SetNumberField(TEXT("total_assets"), TotalAssets);
		AssetsData->SetArrayField(TEXT("assets"), Found);
		FString AssetsText;
		for (const TSharedPtr<FJsonValue>& Entry : Found)
		{
			AssetsText += FString::Printf(TEXT("%s (%d)\n"), *Entry->AsObject()->GetStringField(TEXT("path")), static_cast<int32>(Entry->AsObject()->GetNumberField(TEXT("matches"))));
		}
		AssetsData->SetStringField(TEXT("text"), AssetsText);
		return MakeSuccessResult(AssetsData, FString::Printf(TEXT("'%s' is in %d saved Blueprint(s)"), *Query, TotalAssets));
	}

	// Plain text goes the fast way: the saved search data names the Blueprints, only those are searched
	FString SearchText = Query.TrimStartAndEnd();
	TArray<FString> Words;
	if (SearchText.Len() > 1 && SearchText.StartsWith(TEXT("\"")) && SearchText.EndsWith(TEXT("\"")))
	{
		Words.Add(SearchText.Mid(1, SearchText.Len() - 2).ToLower());
	}
	else if (!SearchText.Contains(TEXT("\"")))
	{
		SearchText.ToLower().ParseIntoArrayWS(Words);
	}
	bool bSyntax = Words.IsEmpty();
	for (const TCHAR* Token : {TEXT("("), TEXT(")"), TEXT("|"), TEXT("&"), TEXT("!"), TEXT(" AND "), TEXT(" OR "), TEXT(" NOT ")})
	{
		bSyntax = bSyntax || (TEXT(" ") + SearchText + TEXT(" ")).Contains(Token, ESearchCase::CaseSensitive);
	}
	bool bEngine = false;
	Arguments->TryGetBoolField(TEXT("engine"), bEngine);
	const bool bFastFilter = FilterStr == TEXT("all") || FilterStr == TEXT("nodes") || FilterStr == TEXT("pins")
		|| FilterStr == TEXT("graphs") || FilterStr == TEXT("variables") || FilterStr == TEXT("components");
	if (!bEngine && !bSyntax && bFastFilter)
	{
		const bool bAll = FilterStr == TEXT("all");
		const auto Matches = [&Words](const FString& Field)
		{
			if (Field.IsEmpty())
			{
				return false;
			}
			for (const FString& Word : Words)
			{
				if (!Field.Contains(Word, ESearchCase::IgnoreCase))
				{
					return false;
				}
			}
			return true;
		};

		FString AssetPath;
		Arguments->TryGetStringField(TEXT("asset_path"), AssetPath);
		TArray<FAssetData> Assets;
		if (AssetPath.IsEmpty())
		{
			IAssetRegistry::GetChecked().GetAssetsByClass(UBlueprint::StaticClass()->GetClassPathName(), Assets, /*bSearchSubClasses=*/true);
		}
		else
		{
			IAssetRegistry::GetChecked().GetAssetsByPackageName(FName(*FPackageName::ObjectPathToPackageName(AssetPath)), Assets);
		}

		// Loaded Blueprints are searched as they are now, with unsaved edits. The rest only when the saved data has every word
		TArray<FAssetData> Candidates;
		TArray<FAssetData> Unindexed;
		// Blueprints whose saved data has the whole text in one piece, not only its words spread around
		TSet<FName> HasWholeText;
		const FString WholeText = FString::Join(Words, TEXT(" "));
		for (const FAssetData& Asset : Assets)
		{
			if (!PathFilter.IsEmpty() && !Asset.PackageName.ToString().Contains(PathFilter, ESearchCase::IgnoreCase))
			{
				continue;
			}
			const UBlueprint* Loaded = Cast<UBlueprint>(Asset.FastGetAsset(false));
			FString Encoded;
			if (!AssetPath.IsEmpty() || (Loaded && Loaded->GetPackage()->IsDirty()))
			{
				Candidates.Add(Asset);
			}
			else if (!Asset.GetTagValue(FBlueprintTags::FindInBlueprintsData, Encoded))
			{
				if (Loaded)
				{
					Candidates.Add(Asset);
				}
				else
				{
					Unindexed.Add(Asset);
				}
			}
			else if (Algo::AllOf(Words, [&Encoded](const FString& Word) { return CountShiftedMatches(Encoded, Word) > 0; }))
			{
				Candidates.Add(Asset);
				if (CountShiftedMatches(Encoded, WholeText) > 0)
				{
					HasWholeText.Add(Asset.PackageName);
				}
			}
		}
		// The director Blueprint of a level sequence has no search data of its own, the names saved in the file tell enough
		TArray<FAssetData> Sequences;
		if (AssetPath.IsEmpty())
		{
			IAssetRegistry::GetChecked().GetAssetsByClass(ULevelSequence::StaticClass()->GetClassPathName(), Sequences);
		}
		for (const FAssetData& Asset : Sequences)
		{
			FString FileName;
			TArray<uint8> Bytes;
			if (!PathFilter.IsEmpty() && !Asset.PackageName.ToString().Contains(PathFilter, ESearchCase::IgnoreCase))
			{
				continue;
			}
			const ULevelSequence* Loaded = Cast<ULevelSequence>(Asset.FastGetAsset(false));
			if (Loaded ? Loaded->GetDirectorBlueprint() != nullptr
				: FPackageName::DoesPackageExist(Asset.PackageName.ToString(), &FileName) && FFileHelper::LoadFileToArray(Bytes, *FileName)
					&& FileHasText(Bytes, TEXT("levelsequencedirector")) && Algo::AllOf(Words, [&Bytes](const FString& Word) { return FileHasText(Bytes, Word); }))
			{
				Candidates.Add(Asset);
			}
		}
		// A few Blueprints without saved search data are opened as well, many would take too long
		if (Unindexed.Num() <= 20)
		{
			Candidates.Append(Unindexed);
			Unindexed.Reset();
		}
		// Loaded ones cost nothing to search, they go first
		Algo::StableSortBy(Candidates, [](const FAssetData& Asset) { return !Asset.IsAssetLoaded(); });

		FString Text;
		TArray<TSharedPtr<FJsonValue>> NotOpened;
		TArray<TSharedPtr<FJsonValue>> NoNodeMatched;
		int32 TotalHits = 0;
		int32 ShownHits = 0;
		int32 BlueprintsMatched = 0;
		int32 Opened = 0;
		for (const FAssetData& Asset : Candidates)
		{
			const FString Path = Asset.PackageName.ToString();
			const bool bWasLoaded = Asset.IsAssetLoaded();
			// Opening more is slow and would show nothing past max_results
			if (!bWasLoaded && (Opened >= 30 || ShownHits >= MaxResults))
			{
				NotOpened.Add(MakeShared<FJsonValueString>(Path));
				continue;
			}
			UObject* Opening = Asset.GetAsset();
			const ULevelSequence* Sequence = Cast<ULevelSequence>(Opening);
			UBlueprint* Blueprint = Sequence ? Sequence->GetDirectorBlueprint() : Cast<UBlueprint>(Opening);
			if (!Blueprint)
			{
				continue;
			}
			if (!bWasLoaded)
			{
				++Opened;
				// Fixups done while loading are not edits of the user
				Blueprint->GetPackage()->SetDirtyFlag(false);
			}

			TArray<FString> Lines;
			int32 BlueprintHits = 0;
			const auto AddHit = [&](const FString& Line)
			{
				++TotalHits;
				++BlueprintHits;
				if (ShownHits < MaxResults)
				{
					Lines.Add(Line);
					++ShownHits;
				}
			};
			if (bAll || FilterStr == TEXT("variables"))
			{
				for (const FBPVariableDescription& Var : Blueprint->NewVariables)
				{
					if (Matches(Var.VarName.ToString()) || Matches(Var.Category.ToString()))
					{
						AddHit(FString::Printf(TEXT("  var %s %s"), *Var.VarName.ToString(), *UEdGraphSchema_K2::TypeToText(Var.VarType).ToString()));
					}
				}
			}
			if ((bAll || FilterStr == TEXT("components")) && Blueprint->SimpleConstructionScript)
			{
				for (const USCS_Node* Component : Blueprint->SimpleConstructionScript->GetAllNodes())
				{
					const FString ClassName = Component->ComponentClass ? Component->ComponentClass->GetName() : FString();
					if (Matches(Component->GetVariableName().ToString()) || Matches(ClassName))
					{
						AddHit(FString::Printf(TEXT("  component %s %s"), *Component->GetVariableName().ToString(), *ClassName));
					}
				}
			}
			TArray<UEdGraph*> Graphs;
			Blueprint->GetAllGraphs(Graphs);
			for (const UEdGraph* Graph : Graphs)
			{
				if ((bAll || FilterStr == TEXT("graphs")) && Matches(Graph->GetName()))
				{
					AddHit(FString::Printf(TEXT("  graph %s"), *Graph->GetName()));
				}
				for (const UEdGraphNode* Node : Graph->Nodes)
				{
					if (!Node)
					{
						continue;
					}
					const FString Title = Node->GetNodeTitle(ENodeTitleType::ListView).ToString();
					FString Found;
					bool bHit = false;
					if (bAll || FilterStr == TEXT("nodes"))
					{
						bHit = Matches(Title);
						if (!bHit && Matches(Node->NodeComment))
						{
							bHit = true;
							Found = TEXT("// ") + Node->NodeComment;
						}
						if (const UK2Node_FunctionEntry* Entry = Cast<UK2Node_FunctionEntry>(Node))
						{
							for (int32 Index = 0; !bHit && Index < Entry->LocalVariables.Num(); ++Index)
							{
								bHit = Matches(Entry->LocalVariables[Index].VarName.ToString());
								Found = bHit ? TEXT("local ") + Entry->LocalVariables[Index].VarName.ToString() : Found;
							}
						}
					}
					if (bAll || FilterStr == TEXT("pins"))
					{
						for (int32 Index = 0; !bHit && Index < Node->Pins.Num(); ++Index)
						{
							const UEdGraphPin* Pin = Node->Pins[Index];
							// The self pin type is the Blueprint class, it would match every node of it
							if (Pin->PinName == UEdGraphSchema_K2::PN_Self)
							{
								continue;
							}
							FString Value = Pin->DefaultValue;
							if (Pin->DefaultObject)
							{
								Value = Pin->DefaultObject->GetName();
							}
							else if (!Pin->DefaultTextValue.IsEmpty())
							{
								Value = Pin->DefaultTextValue.ToString();
							}
							const UObject* PinTypeObject = Pin->PinType.PinSubCategoryObject.Get();
							bHit = Matches(Pin->GetDisplayName().ToString()) || Matches(Pin->PinName.ToString()) || Matches(Value)
								|| (PinTypeObject && Matches(PinTypeObject->GetName()));
							if (bHit)
							{
								Found = Value.IsEmpty() ? Pin->PinName.ToString() : FString::Printf(TEXT("%s = %s"), *Pin->PinName.ToString(), *Value);
							}
						}
					}
					if (bHit)
					{
						AddHit(FString::Printf(TEXT("  %s %s %s%s"), *Graph->GetName(), *Node->NodeGuid.ToString(EGuidFormats::Digits).Left(8),
							*Title.Replace(TEXT("\n"), TEXT(" ")), Found.IsEmpty() ? TEXT("") : *(TEXT(": ") + Found)));
					}
				}
			}

			if (BlueprintHits == 0)
			{
				// The saved data names it, only something the search here does not look at holds the text
				if (!Blueprint->GetPackage()->IsDirty() && HasWholeText.Contains(Asset.PackageName))
				{
					NoNodeMatched.Add(MakeShared<FJsonValueString>(Path));
				}
				continue;
			}
			++BlueprintsMatched;
			if (!Lines.IsEmpty())
			{
				Text += FString::Printf(TEXT("%s (%d)\n%s\n"), *Path, BlueprintHits, *FString::Join(Lines, TEXT("\n")));
			}
		}

		TSharedPtr<FJsonObject> FastData = MakeShared<FJsonObject>();
		FastData->SetStringField(TEXT("query"), Query);
		FastData->SetNumberField(TEXT("total_hits"), TotalHits);
		FastData->SetNumberField(TEXT("blueprints_matched"), BlueprintsMatched);
		FastData->SetStringField(TEXT("text"), Text);
		FString Summary = FString::Printf(TEXT("Found %d matches for '%s' across %d blueprints"), TotalHits, *Query, BlueprintsMatched);
		if (TotalHits > ShownHits)
		{
			Summary += FString::Printf(TEXT(" (showing first %d)"), ShownHits);
		}
		if (!NotOpened.IsEmpty())
		{
			FastData->SetArrayField(TEXT("not_opened"), NotOpened);
			Summary += FString::Printf(TEXT(". %d more Blueprint(s) may have it but were not opened, narrow with path_filter or asset_path"), NotOpened.Num());
		}
		if (!NoNodeMatched.IsEmpty())
		{
			FastData->SetArrayField(TEXT("text_but_no_node"), NoNodeMatched);
			Summary += FString::Printf(TEXT(". %d Blueprint(s) have the text outside nodes, pins, variables and components, engine=true shows where"), NoNodeMatched.Num());
		}
		if (!Unindexed.IsEmpty())
		{
			FastData->SetNumberField(TEXT("unindexed_blueprints"), Unindexed.Num());
			Summary += FString::Printf(TEXT(". %d Blueprint(s) have no saved search data and were not searched"), Unindexed.Num());
		}
		if (!PathFilter.IsEmpty())
		{
			FastData->SetStringField(TEXT("path_filter"), PathFilter);
		}
		return MakeSuccessResult(FastData, Text.IsEmpty() ? Summary : Summary + TEXT("\n") + Text);
	}

	// Reentrancy guard: a stream search monopolizes the FiB manager and (via
	// the pumped wait below) the game thread. Client retries of a slow search
	// used to stack behind the server's game-thread lock and re-run the same
	// expensive scan back-to-back; reject overlap up front instead.
	if (!ClaireonSearchWait::TryAcquireSearchInFlightGuard())
	{
		return MakeErrorResult(TEXT("bp_search is busy: another Blueprint search is already in flight. Concurrent searches are not supported; wait for the in-flight search to complete or time out, then retry."));
	}
	ON_SCOPE_EXIT { ClaireonSearchWait::ReleaseSearchInFlightGuard(); };

	// Drop any previously timed-out searches whose workers have since finished.
	ClaireonSearchWait::ClaireonSearchWait_PruneOrphanedSearches();

	// Run search via FFindInBlueprintSearchManager.
	FFindInBlueprintSearchManager& SearchManager = FFindInBlueprintSearchManager::Get();

	TArray<TSharedPtr<FFindInBlueprintsResult>> RawResults;
	FStreamSearchOptions SearchOptions;
	SearchOptions.MinimiumVersionRequirement = EFiBVersion::FIB_VER_LATEST;
	SearchOptions.ImaginaryDataFilter = SearchFilter;

	TSharedPtr<FStreamSearch> StreamSearch = MakeShared<FStreamSearch>(Query, SearchOptions);

	// The search thread asks the game thread to load string tables and waits for it, while this
	// call holds the game thread. Running those tasks here keeps it moving, and a search never
	// outlives the call: a running one would block the pause before the next garbage collection
	FTaskGraphInterface& TaskGraph = FTaskGraphInterface::Get();
	const bool bCanRunGameThreadTasks = IsInGameThread() && !TaskGraph.IsThreadProcessingTasks(ENamedThreads::GameThread);
	const auto RunGameThreadTasks = [&TaskGraph, bCanRunGameThreadTasks]()
	{
		if (bCanRunGameThreadTasks)
		{
			TaskGraph.ProcessThreadUntilIdle(ENamedThreads::GameThread);
		}
	};

	// FiB deferred indexing only advances inside the manager's game-thread Tick, pumped here
	double MaxWaitSeconds = GetDefault<UClaireonSettings>()->BlueprintSearchTimeoutSeconds;
	double TimeoutOverride = 0.0;
	if (Arguments->TryGetNumberField(TEXT("timeout"), TimeoutOverride) && TimeoutOverride > 0.0)
	{
		MaxWaitSeconds = TimeoutOverride;
	}

	const bool bOnGameThread = IsInGameThread();
	double ElapsedSeconds = 0.0;
	const bool bCompleted = ClaireonSearchWait::WaitForSearchWithHardTimeout(
		MaxWaitSeconds,
		/*IsComplete*/ [&StreamSearch]()
		{
			return StreamSearch->IsComplete();
		},
		/*GetTimeSeconds*/ []()
		{
			return FPlatformTime::Seconds();
		},
		/*PumpIndexing*/ [&SearchManager, bOnGameThread, &RunGameThreadTasks]()
		{
			if (bOnGameThread)
			{
				SearchManager.Tick(0.01f);
			}
			RunGameThreadTasks();
		},
		/*Yield*/ []()
		{
			FPlatformProcess::Sleep(0.01f);
		},
		/*StopAndDrain*/ [&StreamSearch, &SearchManager, &RunGameThreadTasks]()
		{
			// Unregister first so the worker's next ContinueSearchQuery() returns false
			SearchManager.EnsureSearchQueryEnds(StreamSearch.Get());
			StreamSearch->Stop();
			const double DrainDeadline = FPlatformTime::Seconds() + 5.0;
			while (!StreamSearch->IsComplete() && FPlatformTime::Seconds() < DrainDeadline)
			{
				RunGameThreadTasks();
				FPlatformProcess::Sleep(0.01f);
			}
			if (!StreamSearch->IsComplete())
			{
				UE_LOG(LogClaireon, Warning,
					TEXT("[SearchInBlueprints] Stream search worker did not drain within 5s of Stop(); parking it for deferred cleanup."));
				ClaireonSearchWait::ClaireonSearchWait_ParkOrphanedSearch(StreamSearch);
			}
		},
		ElapsedSeconds);

	if (!bCompleted)
	{
		UE_LOG(LogClaireon, Warning, TEXT("[SearchInBlueprints] Search timed out after %.1fs for query: %s"), ElapsedSeconds, *Query);
		return MakeErrorResult(FString::Printf(
			TEXT("Blueprint search timed out after %.0fs and was stopped. Retry with a larger 'timeout'. Query: %s"),
			MaxWaitSeconds, *Query));
	}

	// A search ran to completion: from here on the FiB deferred-indexing
	// backlog has been flushed, so index_status can stop warning about
	// first-search cost.
	ClaireonSearchWait::MarkSearchCompletedThisSession();

	StreamSearch->GetFilteredItems(RawResults);

	// Apply path filter and build hits array
	TArray<TSharedPtr<FJsonValue>> HitsArray;
	TSet<FString> BlueprintPathsSeen;
	int32 TotalHits = 0;

	for (const TSharedPtr<FFindInBlueprintsResult>& TopResult : RawResults)
	{
		if (!TopResult.IsValid())
		{
			continue;
		}

		// Top-level result is the Blueprint itself
		FString BlueprintPath = TopResult->GetDisplayString().ToString();

		// Apply path filter
		if (!PathFilter.IsEmpty() && !BlueprintPath.Contains(PathFilter, ESearchCase::IgnoreCase))
		{
			continue;
		}

		BlueprintPathsSeen.Add(BlueprintPath);

		// Collect all child hits (nodes, pins, etc.)
		// NOTE: Result accessors (GetDisplayString, GetCategory, GetCommentText) are
		// virtual calls on FFindInBlueprintsResult subclasses. We wrap them in a
		// try-style guard (null checks) to avoid crashes if the FiB index contained
		// stale or partially-constructed entries.
		TFunction<void(const TSharedPtr<FFindInBlueprintsResult>&, int32)> CollectHits;
		CollectHits = [&](const TSharedPtr<FFindInBlueprintsResult>& Result, int32 Depth)
		{
			if (!Result.IsValid())
			{
				return;
			}

			// Skip the top-level blueprint entry (Depth == 0), it is the container
			if (Depth > 0)
			{
				TotalHits++;

				if (HitsArray.Num() < MaxResults)
				{
					TSharedPtr<FJsonObject> HitObj = MakeShared<FJsonObject>();
					HitObj->SetStringField(TEXT("blueprint_path"), BlueprintPath);

					FText DisplayText = Result->GetDisplayString();
					FString DisplayStr = DisplayText.IsEmpty() ? TEXT("(unnamed)") : DisplayText.ToString();

					FText CategoryText = Result->GetCategory();
					FString CategoryStr = CategoryText.IsEmpty() ? TEXT("unknown") : CategoryText.ToString();

					HitObj->SetStringField(TEXT("node_title"), DisplayStr);
					HitObj->SetStringField(TEXT("match_type"), CategoryStr);

					// Comment as context if available
					FString Comment = Result->GetCommentText();
					if (!Comment.IsEmpty())
					{
						HitObj->SetStringField(TEXT("context"), Comment);
					}
					else
					{
						HitObj->SetStringField(TEXT("context"), TEXT(""));
					}

					HitsArray.Add(MakeShared<FJsonValueObject>(HitObj));
				}
			}

			// Copy children array before iterating -- the underlying TArray may be
			// modified if the search manager is still processing in the background.
			TArray<TSharedPtr<FFindInBlueprintsResult>> ChildrenCopy = Result->Children;
			for (const TSharedPtr<FFindInBlueprintsResult>& Child : ChildrenCopy)
			{
				CollectHits(Child, Depth + 1);
			}
		};

		CollectHits(TopResult, 0);
	}

	// Build result data
	TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("query"), Query);
	Data->SetNumberField(TEXT("total_hits"), TotalHits);
	Data->SetNumberField(TEXT("blueprints_matched"), BlueprintPathsSeen.Num());
	Data->SetArrayField(TEXT("hits"), HitsArray);

	if (!PathFilter.IsEmpty())
	{
		Data->SetStringField(TEXT("path_filter"), PathFilter);
	}

	// Summary
	FString Summary = FString::Printf(
		TEXT("Found %d matches for '%s' across %d blueprints"),
		TotalHits,
		*Query,
		BlueprintPathsSeen.Num());

	if (TotalHits > MaxResults)
	{
		Summary += FString::Printf(TEXT(" (showing first %d)"), MaxResults);
	}

	return MakeSuccessResult(Data, Summary);
}

bool ClaireonTool_SearchInBlueprints::ParseFilterString(const FString& FilterStr, ESearchQueryFilter& OutFilter)
{
	if (FilterStr.Equals(TEXT("all"), ESearchCase::IgnoreCase))
	{
		OutFilter = ESearchQueryFilter::AllFilter;
		return true;
	}
	if (FilterStr.Equals(TEXT("nodes"), ESearchCase::IgnoreCase))
	{
		OutFilter = ESearchQueryFilter::NodesFilter;
		return true;
	}
	if (FilterStr.Equals(TEXT("pins"), ESearchCase::IgnoreCase))
	{
		OutFilter = ESearchQueryFilter::PinsFilter;
		return true;
	}
	if (FilterStr.Equals(TEXT("graphs"), ESearchCase::IgnoreCase))
	{
		OutFilter = ESearchQueryFilter::GraphsFilter;
		return true;
	}
	if (FilterStr.Equals(TEXT("functions"), ESearchCase::IgnoreCase))
	{
		OutFilter = ESearchQueryFilter::FunctionsFilter;
		return true;
	}
	if (FilterStr.Equals(TEXT("macros"), ESearchCase::IgnoreCase))
	{
		OutFilter = ESearchQueryFilter::MacrosFilter;
		return true;
	}
	if (FilterStr.Equals(TEXT("properties"), ESearchCase::IgnoreCase))
	{
		OutFilter = ESearchQueryFilter::PropertiesFilter;
		return true;
	}
	if (FilterStr.Equals(TEXT("variables"), ESearchCase::IgnoreCase))
	{
		OutFilter = ESearchQueryFilter::VariablesFilter;
		return true;
	}
	if (FilterStr.Equals(TEXT("components"), ESearchCase::IgnoreCase))
	{
		OutFilter = ESearchQueryFilter::ComponentsFilter;
		return true;
	}

	return false;
}

void ClaireonTool_SearchInBlueprints::FormatResultTree(const TSharedPtr<FFindInBlueprintsResult>& Result, int32 Depth, FString& OutText)
{
	if (!Result.IsValid())
	{
		return;
	}

	// Build indentation
	FString Indent;
	if (Depth == 0)
	{
		Indent = TEXT("=== ");
	}
	else
	{
		for (int32 i = 0; i < Depth; ++i)
		{
			Indent += TEXT("  ");
		}
	}

	// Format this node
	FString NodeText = FormatResultNode(Result);
	if (!NodeText.IsEmpty())
	{
		if (Depth == 0)
		{
			// Top-level blueprint entry: === DisplayText ===
			OutText += FString::Printf(TEXT("=== %s ===\n"), *NodeText);
		}
		else
		{
			OutText += FString::Printf(TEXT("%s%s\n"), *Indent, *NodeText);
		}
	}

	// Recurse into children
	for (const TSharedPtr<FFindInBlueprintsResult>& Child : Result->Children)
	{
		FormatResultTree(Child, Depth + 1, OutText);
	}
}

FString ClaireonTool_SearchInBlueprints::FormatResultNode(const TSharedPtr<FFindInBlueprintsResult>& Result)
{
	if (!Result.IsValid())
	{
		return FString();
	}

	FString DisplayStr = Result->GetDisplayString().ToString();
	if (DisplayStr.IsEmpty())
	{
		return FString();
	}

	// Append category if available
	FText Category = Result->GetCategory();
	if (!Category.IsEmpty())
	{
		DisplayStr += FString::Printf(TEXT(" [%s]"), *Category.ToString());
	}

	// Append comment if available
	FString Comment = Result->GetCommentText();
	if (!Comment.IsEmpty())
	{
		DisplayStr += FString::Printf(TEXT(" // %s"), *Comment);
	}

	return DisplayStr;
}

bool ClaireonTool_SearchInBlueprints::FileHasText(const TArray<uint8>& Bytes, const FString& LowerText)
{
	const auto Lower = [](uint8 C) { return C >= 'A' && C <= 'Z' ? uint8(C + 32) : C; };
	for (int32 Start = 0; Start + LowerText.Len() <= Bytes.Num(); ++Start)
	{
		int32 Index = 0;
		while (Index < LowerText.Len() && Lower(Bytes[Start + Index]) == LowerText[Index])
		{
			++Index;
		}
		if (Index == LowerText.Len())
		{
			return true;
		}
	}
	return false;
}

int32 ClaireonTool_SearchInBlueprints::CountShiftedMatches(const FString& Encoded, const FString& LowerQuery)
{
	// The saved search data keeps every character one code higher, compared here without decoding it
	int32 Matches = 0;
	const int32 Last = Encoded.Len() - LowerQuery.Len();
	for (int32 Start = 0; Start <= Last; ++Start)
	{
		int32 Index = 0;
		while (Index < LowerQuery.Len() && FChar::ToLower(TCHAR(Encoded[Start + Index] - 1)) == LowerQuery[Index])
		{
			++Index;
		}
		if (Index == LowerQuery.Len())
		{
			++Matches;
			Start += Index - 1;
		}
	}
	return Matches;
}
