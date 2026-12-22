// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Tools/ClaireonTreeText.h"

class UPCGGraph;
class UPCGGraphInstance;
class UPCGNode;
class UPCGPin;
struct FInstancedPropertyBag;

/** PCG graph as text, read and edited in the same form */
class FClaireonPCGScript
{
public:
	/** Graph is the asset, or a copy of Original that takes the errors of a script */
	explicit FClaireonPCGScript(UPCGGraph* Graph, const UPCGGraph* Original = nullptr);

	/** Changed properties, parameters and all nodes with the links into them, sources first */
	FString Write() const;
	/** Runs the script, stops at the first error. Links are made last, so the order of the nodes is free */
	bool Run(const FString& Script, FString& OutError);
	/** Gives new nodes a place right of what feeds them */
	void PlaceNew();
	/** What the script did and the names of new nodes */
	FString Report() const;
	static UPCGGraph* MakeCopy(UPCGGraph* Graph);

private:
	/** 'Pin <- #Node.Pin, #Node.Pin' */
	struct FLink
	{
		UPCGNode* Target = nullptr;
		FString Pin;
		FString Sources;
	};

	void WriteNode(UPCGNode* Node, FString& Out) const;
	void WriteParameters(const FInstancedPropertyBag& Bag, bool bTypes, const UPCGGraphInstance* Overrides, const UObject* Owner, const FString& Indent, FString& Out) const;
	bool RunNode(const FClaireonTreeText::FNodeLine& Line, UPCGNode*& OutNode, FString& OutError);
	bool RunValue(UPCGNode* Node, const FString& Line, FString& OutError);
	bool RunParameter(const FString& Line, FString& OutError);
	/** A parameter of the graph that a subgraph node runs */
	bool RunOverride(UPCGNode* Node, const FString& Line, FString& OutError);
	/** Value of an input pin that has no link */
	bool RunPinValue(UPCGNode* Node, const FString& Line, bool& bOutFound, FString& OutError);
	bool SetSettingsAsset(UPCGNode* Node, const FString& Path, FString& OutError);
	bool RunLink(const FLink& Link, FString& OutError);
	bool Remove(const FString& Id, FString& OutError);

	UPCGNode* Find(const FString& Id) const;
	/** Nodes of the graph with its input and output */
	TArray<UPCGNode*> AllNodes() const;
	FString Id(const UPCGNode* Node) const;
	static TArray<UPCGNode*> SourcesOf(const UPCGNode* Node);
	static FString PinNames(const TArray<TObjectPtr<UPCGPin>>& Pins);
	static FIntPoint Size(const UPCGNode* Node);

	UPCGGraph* Graph = nullptr;
	const UPCGGraph* Checked = nullptr;
	TArray<UPCGNode*> NewNodes;
	TArray<FLink> Links;
	int32 ValuesSet = 0;
	int32 LinksMade = 0;
	int32 Removed = 0;
};
