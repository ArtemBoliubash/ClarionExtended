// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Tools/ClaireonTreeText.h"

class UBehaviorTree;
class UBehaviorTreeGraph;
class UBehaviorTreeGraphNode;

/** Behavior Tree as indented text, read and edited in the same form */
class FClaireonBehaviorTreeScript
{
public:
	explicit FClaireonBehaviorTreeScript(UBehaviorTree* InTree);

	/** The tree, changed properties only */
	FString Write() const;
	/** Runs the script on the tree of this object, stops at the first error */
	bool Run(const FString& Script, FString& OutError);
	/** Places the changed nodes and builds the runtime tree */
	void Finish();
	/** What the script did and the ids of new nodes */
	FString Report() const;

private:
	void WriteNode(const UBehaviorTreeGraphNode* Node, const FString& Indent, FString& Out) const;
	FString ShortId(const UBehaviorTreeGraphNode* Node) const;
	TArray<UBehaviorTreeGraphNode*> AllNodes() const;
	UBehaviorTreeGraphNode* FindNode(const FString& Id, FString& OutError) const;
	bool RunNodeLine(const FClaireonTreeText::FNodeLine& Line, UBehaviorTreeGraphNode* Above, UBehaviorTreeGraphNode*& OutNode, FString& OutError);
	bool RunPropertyLine(UBehaviorTreeGraphNode* Node, const FString& Line, FString& OutError);
	bool Attach(UBehaviorTreeGraphNode* Node, UBehaviorTreeGraphNode* Above, int32 Index, FString& OutError);
	void Remove(UBehaviorTreeGraphNode* Node);

	UBehaviorTree* Tree = nullptr;
	UBehaviorTreeGraph* Graph = nullptr;
	TMap<FString, UBehaviorTreeGraphNode*> Names;
	TArray<UBehaviorTreeGraphNode*> NewNodes;
	TSet<UBehaviorTreeGraphNode*> Moved;
	TSet<UBehaviorTreeGraphNode*> Grown;
	int32 ValuesSet = 0;
	int32 Removed = 0;
	int32 LooseRemoved = 0;
	int32 OwnersRepaired = 0;
};
