// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

class UBehaviorTreeGraphNode;

/** Places changed Behavior Tree nodes without moving the rest of the tree more than needed */
class FClaireonBehaviorTreeLayout
{
public:
	/** Created nodes get a place under their parent, moved ones too, nodes that only grew push their neighbours away */
	static void Place(const TSet<UBehaviorTreeGraphNode*>& Created, const TSet<UBehaviorTreeGraphNode*>& Moved, const TSet<UBehaviorTreeGraphNode*>& Grown);
	/** Children of a node in execution order */
	static TArray<UBehaviorTreeGraphNode*> Children(const UBehaviorTreeGraphNode* Node);
	static UBehaviorTreeGraphNode* Parent(const UBehaviorTreeGraphNode* Node);
	/** Position and estimated size of a node with its services and decorators */
	static FBox2D Box(const UBehaviorTreeGraphNode* Node);

private:
	static void ArrangeNew(UBehaviorTreeGraphNode* Node, const TSet<UBehaviorTreeGraphNode*>& Fresh);
	static void PutInRow(UBehaviorTreeGraphNode* Node);
	static void MakeRoom(UBehaviorTreeGraphNode* Node);
	static void SpreadChildren(const UBehaviorTreeGraphNode* Node);
	static void Shift(UBehaviorTreeGraphNode* Node, int32 X, int32 Y);
	static void CollectBoxes(const UBehaviorTreeGraphNode* Node, TArray<FBox2D>& Out);
};
