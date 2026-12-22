// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

class UEdGraph;
class UEdGraphNode;
class UEdGraphPin;

/** Node sizes and pin centre heights, measured from the graph editor where it is open; -1 marks an unknown pin */
struct FClaireonLayoutMetrics
{
	TMap<const UEdGraphNode*, FIntPoint> Sizes;
	TMap<const UEdGraphNode*, TArray<int32>> InputY;
	TMap<const UEdGraphNode*, TArray<int32>> OutputY;
	/** Boxes of the visible pins inside their node */
	TMap<const UEdGraphPin*, FBox2D> PinBoxes;
};

/** Blueprint graph layout: exec flow left to right on straight rows, data inputs left of their reader on the height of the pin they drive */
class FClaireonBlueprintLayout
{
public:
	/** Moves Nodes into place and returns the size used for every node; comment boxes among them wrap their members */
	static TMap<const UEdGraphNode*, FIntPoint> Arrange(const TArray<UEdGraphNode*>& Nodes, const FClaireonLayoutMetrics& Metrics);
	/** Moves the nodes around a piece that was just placed: what runs after it goes right, lower rows go down,
	 * comment boxes keep their nodes. PiecePlaces are the positions of the piece before it was placed */
	static void MakeRoom(UEdGraph* Graph, const TArray<UEdGraphNode*>& Piece, const TSet<const UEdGraphNode*>& NewNodes, const TSet<const UEdGraphNode*>& Waiting, const TMap<const UEdGraphNode*, FIntPoint>& PiecePlaces, const FClaireonLayoutMetrics& Metrics);

private:
	/** An exec node with the data nodes that feed it first, or a lone data node with its feeders */
	struct FUnit
	{
		UEdGraphNode* Main = nullptr;
		TArray<UEdGraphNode*> Nodes;
		/** Units its exec wires lead to, without the wires that close a loop */
		TArray<int32> Next;
		bool bMoved = false;
	};
	static TArray<FUnit> CollectUnits(const UEdGraph* Graph);
	static void OrderUnits(TArray<FUnit>& Units);
	static TSet<int32> UnitsAfter(const TArray<FUnit>& Units, int32 Start);
	static void ShiftUnit(FUnit& Unit, int32 X, int32 Y);

	struct FNode
	{
		UEdGraphNode* Graph = nullptr;
		FIntPoint Size = FIntPoint::ZeroValue;
		TArray<UEdGraphPin*> Inputs;
		TArray<UEdGraphPin*> Outputs;
		TArray<int32> InputY;
		TArray<int32> OutputY;
		bool bExec = false;

		// Data node: the node it feeds inside its cluster, INDEX_NONE for a cluster root
		int32 Parent = INDEX_NONE;
		// Index of the reader input it drives and of its own output on that wire
		int32 ParentInput = INDEX_NONE;
		int32 OutputIndex = INDEX_NONE;
		TArray<int32> Children;

		// Position inside the cluster of its root, then in the graph
		FIntPoint Local = FIntPoint::ZeroValue;
		FIntPoint Position = FIntPoint::ZeroValue;

		// Cluster root only: extent of the cluster around the root, root top left at the origin
		FIntPoint BlockMin = FIntPoint::ZeroValue;
		FIntPoint BlockMax = FIntPoint::ZeroValue;
		bool bPlaced = false;
	};

	static void Measure(FNode& Node, const FClaireonLayoutMetrics& Metrics);
	static bool IsExecPin(const UEdGraphPin* Pin);
	static int32 ExecInY(const FNode& Node);
	static void PlaceInputs(TArray<FNode>& Nodes, int32 Consumer, TArray<int32>& Cluster, TArray<int32> Lanes);
	static void BuildCluster(TArray<FNode>& Nodes, int32 Root);
	static void PlaceExec(TArray<FNode>& Nodes, const TArray<TArray<TPair<int32, int32>>>& ExecOut, int32 Index, TArray<FIntRect>& Placed, TOptional<FIntPoint> From);
};
