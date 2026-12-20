// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Layout/ClaireonBlueprintLayout.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_K2.h"
#include "K2Node.h"
#include "K2Node_VariableGet.h"
#include "Layout/SlateRect.h"

bool FClaireonBlueprintLayout::IsExecPin(const UEdGraphPin* Pin)
{
	return Pin && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec;
}

void FClaireonBlueprintLayout::Measure(FNode& Node, const FClaireonLayoutMetrics& Metrics)
{
	for (UEdGraphPin* Pin : Node.Graph->Pins)
	{
		if (!Pin || Pin->bHidden)
		{
			continue;
		}
		(Pin->Direction == EGPD_Input ? Node.Inputs : Node.Outputs).Add(Pin);
		Node.bExec = Node.bExec || IsExecPin(Pin);
	}

	// Estimate from the title and pin labels, an unwired input also shows its value box
	int32 MaxIn = 0;
	for (const UEdGraphPin* Pin : Node.Inputs)
	{
		int32 Len = Pin->GetDisplayName().ToString().Len();
		if (Pin->LinkedTo.IsEmpty() && !IsExecPin(Pin) && !Pin->bDefaultValueIsIgnored)
		{
			Len += FMath::Clamp(Pin->GetDefaultAsString().Len(), 4, 24) + 4;
		}
		MaxIn = FMath::Max(MaxIn, Len);
	}
	int32 MaxOut = 0;
	for (const UEdGraphPin* Pin : Node.Outputs)
	{
		MaxOut = FMath::Max(MaxOut, Pin->GetDisplayName().ToString().Len());
	}
	TArray<FString> TitleLines;
	Node.Graph->GetNodeTitle(ENodeTitleType::FullTitle).ToString().ParseIntoArrayLines(TitleLines);
	int32 TitleLen = 0;
	for (const FString& Line : TitleLines)
	{
		TitleLen = FMath::Max(TitleLen, Line.Len());
	}
	const int32 Rows = FMath::Max(Node.Inputs.Num(), Node.Outputs.Num());
	const UK2Node* K2Node = Cast<UK2Node>(Node.Graph);
	const bool bCompact = K2Node && (K2Node->IsA<UK2Node_VariableGet>() || K2Node->ShouldDrawCompact());
	const int32 Header = bCompact ? 8 : 16 + 16 * FMath::Max(1, TitleLines.Num());
	if (bCompact)
	{
		Node.Size = FIntPoint(FMath::Max(100, 70 + 8 * (MaxIn + MaxOut)), FMath::Max(44, 26 * Rows + 18));
	}
	else
	{
		Node.Size = FIntPoint(FMath::Max(140, FMath::Max(8 * TitleLen + 50, 7 * (MaxIn + MaxOut) + 70)), Header + 26 * Rows + 12);
	}
	for (int32 Index = 0; Index < Node.Inputs.Num(); ++Index)
	{
		Node.InputY.Add(Header + 14 + 26 * Index);
	}
	for (int32 Index = 0; Index < Node.Outputs.Num(); ++Index)
	{
		Node.OutputY.Add(Header + 14 + 26 * Index);
	}

	// Measured values win where the editor has them
	if (const FIntPoint* Measured = Metrics.Sizes.Find(Node.Graph))
	{
		Node.Size = *Measured;
	}
	const TArray<int32>* MeasuredIn = Metrics.InputY.Find(Node.Graph);
	for (int32 Index = 0; MeasuredIn && Index < Node.InputY.Num() && Index < MeasuredIn->Num(); ++Index)
	{
		if ((*MeasuredIn)[Index] >= 0)
		{
			Node.InputY[Index] = (*MeasuredIn)[Index];
		}
	}
	const TArray<int32>* MeasuredOut = Metrics.OutputY.Find(Node.Graph);
	for (int32 Index = 0; MeasuredOut && Index < Node.OutputY.Num() && Index < MeasuredOut->Num(); ++Index)
	{
		if ((*MeasuredOut)[Index] >= 0)
		{
			Node.OutputY[Index] = (*MeasuredOut)[Index];
		}
	}
}

int32 FClaireonBlueprintLayout::ExecInY(const FNode& Node)
{
	for (int32 Index = 0; Index < Node.Inputs.Num(); ++Index)
	{
		if (IsExecPin(Node.Inputs[Index]))
		{
			return Node.InputY[Index];
		}
	}
	// An event has no exec input, its first exec output holds the rail
	for (int32 Index = 0; Index < Node.Outputs.Num(); ++Index)
	{
		if (IsExecPin(Node.Outputs[Index]))
		{
			return Node.OutputY[Index];
		}
	}
	return Node.Size.Y / 2;
}

void FClaireonBlueprintLayout::PlaceInputs(TArray<FNode>& Nodes, int32 Consumer, TArray<int32>& Cluster, TArray<int32> Lanes)
{
	// Wires from outside the cluster reach their pins straight from the left, the inputs keep off those heights
	for (int32 In = 0; In < Nodes[Consumer].Inputs.Num(); ++In)
	{
		for (const UEdGraphPin* Linked : Nodes[Consumer].Inputs[In]->LinkedTo)
		{
			const bool bFromChild = Nodes[Consumer].Children.ContainsByPredicate([&Nodes, Linked](int32 Child)
			{
				return Nodes[Child].Graph == Linked->GetOwningNode();
			});
			if (!bFromChild)
			{
				Lanes.Add(Nodes[Consumer].Local.Y + Nodes[Consumer].InputY[In]);
				break;
			}
		}
	}

	for (const int32 Child : Nodes[Consumer].Children)
	{
		const FNode& Reader = Nodes[Consumer];
		FNode& Node = Nodes[Child];

		// Left of the reader with its output level with the pin it drives
		Node.Local.X = Reader.Local.X - 40 - Node.Size.X;
		Node.Local.Y = Reader.Local.Y + Reader.InputY[Node.ParentInput] - Node.OutputY[Node.OutputIndex];

		// Stays below the wire of the linked pin above it on the reader
		for (int32 Above = Node.ParentInput - 1; Above >= 0; --Above)
		{
			if (!Reader.Inputs[Above]->LinkedTo.IsEmpty())
			{
				Node.Local.Y = FMath::Max(Node.Local.Y, Reader.Local.Y + Reader.InputY[Above] + 26);
				break;
			}
		}

		for (bool bMoved = true; bMoved;)
		{
			bMoved = false;
			for (const int32 Other : Cluster)
			{
				const FNode& Placed = Nodes[Other];
				if (Node.Local.X < Placed.Local.X + Placed.Size.X + 30 && Placed.Local.X < Node.Local.X + Node.Size.X + 30
					&& Node.Local.Y < Placed.Local.Y + Placed.Size.Y + 25 && Placed.Local.Y < Node.Local.Y + Node.Size.Y + 25)
				{
					Node.Local.Y = Placed.Local.Y + Placed.Size.Y + 25;
					bMoved = true;
				}
			}
			for (const int32 Lane : Lanes)
			{
				if (Node.Local.Y < Lane + 16 && Lane - 16 < Node.Local.Y + Node.Size.Y)
				{
					Node.Local.Y = Lane + 16;
					bMoved = true;
				}
			}
		}
		Cluster.Add(Child);
		PlaceInputs(Nodes, Child, Cluster, Lanes);
	}
}

void FClaireonBlueprintLayout::BuildCluster(TArray<FNode>& Nodes, int32 Root)
{
	Nodes[Root].Local = FIntPoint::ZeroValue;
	TArray<int32> Cluster = { Root };
	PlaceInputs(Nodes, Root, Cluster, {});

	// Inputs of an exec node sit below its exec wire
	if (Nodes[Root].bExec && Cluster.Num() > 1)
	{
		int32 Top = MAX_int32;
		for (int32 Member = 1; Member < Cluster.Num(); ++Member)
		{
			Top = FMath::Min(Top, Nodes[Cluster[Member]].Local.Y);
		}
		const int32 Delta = ExecInY(Nodes[Root]) + 26 - Top;
		for (int32 Member = 1; Delta > 0 && Member < Cluster.Num(); ++Member)
		{
			Nodes[Cluster[Member]].Local.Y += Delta;
		}
	}

	FIntPoint Min = FIntPoint::ZeroValue;
	FIntPoint Max = Nodes[Root].Size;
	for (const int32 Member : Cluster)
	{
		Min = Min.ComponentMin(Nodes[Member].Local);
		Max = Max.ComponentMax(Nodes[Member].Local + Nodes[Member].Size);
	}
	Nodes[Root].BlockMin = Min;
	Nodes[Root].BlockMax = Max;
}

void FClaireonBlueprintLayout::PlaceExec(TArray<FNode>& Nodes, const TArray<TArray<TPair<int32, int32>>>& ExecOut, int32 Index, TArray<FIntRect>& Placed, TOptional<FIntPoint> From)
{
	// The row: the node and the chain of first exec outputs after it, moved down together until every cluster is clear
	TArray<int32> Row = { Index };
	Nodes[Index].bPlaced = true;
	for (int32 Current = Index; Current != INDEX_NONE;)
	{
		int32 Next = INDEX_NONE;
		for (const TPair<int32, int32>& Link : ExecOut[Current])
		{
			if (!Nodes[Link.Value].bPlaced)
			{
				Next = Link.Value;
				Nodes[Next].bPlaced = true;
				Nodes[Next].Position.X = FMath::Max(Nodes[Next].Position.X, Nodes[Current].Position.X + Nodes[Current].BlockMax.X + 60 - Nodes[Next].BlockMin.X);
				Nodes[Next].Position.Y = Nodes[Current].Position.Y + Nodes[Current].OutputY[Link.Key] - ExecInY(Nodes[Next]);
				Row.Add(Next);
				break;
			}
		}
		Current = Next;
	}
	for (bool bMoved = true; bMoved;)
	{
		bMoved = false;
		for (const int32 Member : Row)
		{
			const FNode& Node = Nodes[Member];
			const FIntRect Mine(Node.Position + Node.BlockMin, Node.Position + Node.BlockMax);
			for (const FIntRect& Other : Placed)
			{
				if (Mine.Min.X < Other.Max.X && Other.Min.X < Mine.Max.X
					&& Mine.Min.Y < Other.Max.Y + 40 && Other.Min.Y < Mine.Max.Y + 40)
				{
					const int32 Delta = Other.Max.Y + 40 - Mine.Min.Y;
					for (const int32 Moved : Row)
					{
						Nodes[Moved].Position.Y += Delta;
					}
					bMoved = true;
					break;
				}
			}
			if (bMoved)
			{
				break;
			}
		}

		// The wire down to a row pushed below other nodes passes the nodes under its pin in the first free gap, the row
		// starts right of it
		if (!bMoved && From.IsSet())
		{
			const FNode& Head = Nodes[Index];
			const int32 Top = FMath::Min(From->Y, Head.Position.Y + ExecInY(Head));
			const int32 Bottom = FMath::Max(From->Y, Head.Position.Y + ExecInY(Head));
			TArray<int32> Gaps = { From->X + 40 };
			for (const FIntRect& Other : Placed)
			{
				if (Other.Max.X > From->X && Other.Min.Y > Top && Other.Min.Y < Bottom)
				{
					Gaps.Add(Other.Max.X + 40);
				}
			}
			Gaps.Sort();
			for (const int32 Gap : Gaps)
			{
				const bool bBlocked = Placed.ContainsByPredicate([Gap, Top, Bottom](const FIntRect& Other)
				{
					return Other.Min.X < Gap + 30 && Gap - 30 < Other.Max.X && Other.Min.Y > Top && Other.Min.Y < Bottom;
				});
				if (bBlocked)
				{
					continue;
				}
				const int32 Shift = Gap + 100 - Head.Position.X;
				if (Shift > 0)
				{
					for (const int32 Moved : Row)
					{
						Nodes[Moved].Position.X += Shift;
					}
					bMoved = true;
				}
				break;
			}
		}
	}
	for (const int32 Member : Row)
	{
		const FNode& Node = Nodes[Member];
		Placed.Add(FIntRect(Node.Position + Node.BlockMin, Node.Position + Node.BlockMax));
	}

	// Other exec outputs start rows below the wire above them
	for (const int32 Member : Row)
	{
		const FNode& Node = Nodes[Member];
		int32 LastPinY = INDEX_NONE;
		for (const TPair<int32, int32>& Link : ExecOut[Member])
		{
			FNode& Child = Nodes[Link.Value];
			if (!Child.bPlaced && LastPinY != INDEX_NONE)
			{
				Child.Position.X = FMath::Max(Child.Position.X, Node.Position.X + Node.BlockMax.X + 140 - Child.BlockMin.X);
				Child.Position.Y = Node.Position.Y + FMath::Max(Node.OutputY[Link.Key] - ExecInY(Child), LastPinY + 26);
				PlaceExec(Nodes, ExecOut, Link.Value, Placed, Node.Position + FIntPoint(Node.Size.X, Node.OutputY[Link.Key]));
			}
			LastPinY = Node.OutputY[Link.Key];
		}
	}
}

TMap<const UEdGraphNode*, FIntPoint> FClaireonBlueprintLayout::Arrange(const TArray<UEdGraphNode*>& GraphNodes, const FClaireonLayoutMetrics& Metrics)
{
	TArray<FNode> Nodes;
	TMap<const UEdGraphNode*, int32> IndexOf;
	TArray<UEdGraphNode_Comment*> Comments;
	for (UEdGraphNode* GraphNode : GraphNodes)
	{
		if (!IsValid(GraphNode))
		{
			continue;
		}
		if (UEdGraphNode_Comment* Comment = Cast<UEdGraphNode_Comment>(GraphNode))
		{
			Comments.Add(Comment);
			continue;
		}
		IndexOf.Add(GraphNode, Nodes.Num());
		FNode& Node = Nodes.AddDefaulted_GetRef();
		Node.Graph = GraphNode;
		Measure(Node, Metrics);
	}
	TMap<const UEdGraphNode*, FIntPoint> Sizes;
	if (Nodes.IsEmpty())
	{
		return Sizes;
	}
	const int32 Count = Nodes.Num();

	// Comment members: the nodes listed under it and the nodes inside its box before the layout
	TArray<TArray<int32>> CommentMembers;
	for (const UEdGraphNode_Comment* Comment : Comments)
	{
		TArray<int32>& Members = CommentMembers.AddDefaulted_GetRef();
		const FIntRect Box(Comment->NodePosX, Comment->NodePosY, Comment->NodePosX + Comment->NodeWidth, Comment->NodePosY + Comment->NodeHeight);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FIntPoint Min(Nodes[Index].Graph->NodePosX, Nodes[Index].Graph->NodePosY);
			if (Box.Contains(Min) && Box.Contains(Min + Nodes[Index].Size - FIntPoint(1, 1)))
			{
				Members.Add(Index);
			}
		}
		for (const UObject* Member : Comment->GetNodesUnderComment())
		{
			if (const int32* Index = IndexOf.Find(Cast<UEdGraphNode>(Member)))
			{
				Members.AddUnique(*Index);
			}
		}
	}

	// Exec wires inside the set: per node the output index and target of each
	TArray<TArray<TPair<int32, int32>>> ExecOut;
	TArray<TArray<int32>> ExecPreds;
	ExecOut.SetNum(Count);
	ExecPreds.SetNum(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		for (int32 Out = 0; Out < Nodes[Index].Outputs.Num(); ++Out)
		{
			if (!IsExecPin(Nodes[Index].Outputs[Out]))
			{
				continue;
			}
			for (const UEdGraphPin* Linked : Nodes[Index].Outputs[Out]->LinkedTo)
			{
				const int32* Target = IndexOf.Find(Linked->GetOwningNode());
				if (Target && *Target != Index && Nodes[*Target].bExec)
				{
					ExecOut[Index].Add(TPair<int32, int32>(Out, *Target));
					ExecPreds[*Target].AddUnique(Index);
				}
			}
		}
	}

	// Entries in the reading order the graph had: top to bottom, then left to right
	TArray<int32> Roots;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (Nodes[Index].bExec && ExecPreds[Index].IsEmpty())
		{
			Roots.Add(Index);
		}
	}
	Roots.StableSort([&Nodes](int32 A, int32 B)
	{
		const UEdGraphNode* NodeA = Nodes[A].Graph;
		const UEdGraphNode* NodeB = Nodes[B].Graph;
		return NodeA->NodePosY != NodeB->NodePosY ? NodeA->NodePosY < NodeB->NodePosY : NodeA->NodePosX < NodeB->NodePosX;
	});

	// Exec order from a walk over the entries; a wire back into the walk is a loop and orders nothing
	TArray<uint8> Visit;
	Visit.Init(0, Count);
	TArray<int32> PostOrder;
	const auto WalkExec = [&ExecOut, &Visit, &PostOrder](int32 Root)
	{
		if (Visit[Root] != 0)
		{
			return;
		}
		TArray<TPair<int32, int32>> Stack;
		Stack.Push(TPair<int32, int32>(Root, 0));
		Visit[Root] = 1;
		while (!Stack.IsEmpty())
		{
			const int32 Current = Stack.Last().Key;
			const int32 Edge = Stack.Last().Value;
			if (Edge < ExecOut[Current].Num())
			{
				++Stack.Last().Value;
				const int32 Next = ExecOut[Current][Edge].Value;
				if (Visit[Next] == 0)
				{
					Visit[Next] = 1;
					Stack.Push(TPair<int32, int32>(Next, 0));
				}
				continue;
			}
			Visit[Current] = 2;
			PostOrder.Add(Current);
			Stack.Pop();
		}
	};
	for (const int32 Root : Roots)
	{
		WalkExec(Root);
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (Nodes[Index].bExec && Visit[Index] == 0)
		{
			Roots.Add(Index);
			WalkExec(Index);
		}
	}
	TArray<int32> Topo;
	TArray<int32> TopoIndex;
	TopoIndex.Init(MAX_int32, Count);
	for (int32 Index = PostOrder.Num() - 1; Index >= 0; --Index)
	{
		TopoIndex[PostOrder[Index]] = Topo.Num();
		Topo.Add(PostOrder[Index]);
	}

	// A data node joins its earliest exec reader, a data reader only when no exec node reads it
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FNode& Node = Nodes[Index];
		if (Node.bExec)
		{
			continue;
		}
		for (int32 Out = 0; Out < Node.Outputs.Num(); ++Out)
		{
			for (const UEdGraphPin* Linked : Node.Outputs[Out]->LinkedTo)
			{
				const int32* Reader = IndexOf.Find(Linked->GetOwningNode());
				if (!Reader || *Reader == Index)
				{
					continue;
				}
				const int32 InputIndex = Nodes[*Reader].Inputs.IndexOfByKey(Linked);
				if (InputIndex == INDEX_NONE)
				{
					continue;
				}
				bool bBetter = Node.Parent == INDEX_NONE;
				if (!bBetter && Nodes[*Reader].bExec)
				{
					bBetter = !Nodes[Node.Parent].bExec || TopoIndex[*Reader] < TopoIndex[Node.Parent];
				}
				if (bBetter)
				{
					Node.Parent = *Reader;
					Node.ParentInput = InputIndex;
					Node.OutputIndex = Out;
				}
			}
		}
	}
	// Data loops have no root, cut them where they close
	for (int32 Index = 0; Index < Count; ++Index)
	{
		int32 Walk = Nodes[Index].Parent;
		int32 Hops = 0;
		while (Walk != INDEX_NONE && Walk != Index && Hops < Count)
		{
			Walk = Nodes[Walk].Parent;
			++Hops;
		}
		if (Walk == Index || Hops >= Count)
		{
			Nodes[Index].Parent = INDEX_NONE;
		}
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (Nodes[Index].Parent != INDEX_NONE)
		{
			Nodes[Nodes[Index].Parent].Children.Add(Index);
		}
	}
	for (FNode& Node : Nodes)
	{
		Node.Children.StableSort([&Nodes](int32 A, int32 B)
		{
			return Nodes[A].ParentInput < Nodes[B].ParentInput;
		});
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (Nodes[Index].Parent == INDEX_NONE)
		{
			BuildCluster(Nodes, Index);
		}
	}

	// X: the cluster of a node starts right of the clusters of the exec nodes before it
	for (const int32 Index : Topo)
	{
		FNode& Node = Nodes[Index];
		int32 X = -Node.BlockMin.X;
		for (const int32 Pred : ExecPreds[Index])
		{
			if (TopoIndex[Pred] >= TopoIndex[Index])
			{
				continue;
			}
			// Branching and merging get room for the wires to turn
			int32 Gap = ExecPreds[Index].Num() > 1 ? 140 : 60;
			for (const TPair<int32, int32>& Link : ExecOut[Pred])
			{
				if (Link.Key != ExecOut[Pred][0].Key)
				{
					Gap = 140;
				}
			}
			X = FMath::Max(X, Nodes[Pred].Position.X + Nodes[Pred].BlockMax.X + Gap - Node.BlockMin.X);
		}
		Node.Position.X = X;
	}

	// Y: rows down the exec tree from each entry, a cluster moves down until it clears every placed one
	TArray<FIntRect> Placed;
	for (const int32 Root : Roots)
	{
		if (!Nodes[Root].bPlaced)
		{
			PlaceExec(Nodes, ExecOut, Root, Placed, {});
		}
	}

	// Data clusters that feed nothing in the set stack below everything
	int32 Bottom = 0;
	for (const FIntRect& Rect : Placed)
	{
		Bottom = FMath::Max(Bottom, Rect.Max.Y);
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (Nodes[Index].bExec || Nodes[Index].Parent != INDEX_NONE)
		{
			continue;
		}
		Nodes[Index].Position = FIntPoint(-Nodes[Index].BlockMin.X, Bottom + 80 - Nodes[Index].BlockMin.Y);
		Bottom += 80 + Nodes[Index].BlockMax.Y - Nodes[Index].BlockMin.Y;
	}
	// A comment holds the whole cluster of each node in it
	TArray<int32> RootOf;
	RootOf.SetNum(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		int32 Root = Index;
		while (Nodes[Root].Parent != INDEX_NONE)
		{
			Root = Nodes[Root].Parent;
		}
		RootOf[Index] = Root;
	}
	TArray<TArray<int32>> CommentRoots;
	for (const TArray<int32>& Members : CommentMembers)
	{
		TArray<int32>& MemberRoots = CommentRoots.AddDefaulted_GetRef();
		for (const int32 Index : Members)
		{
			MemberRoots.AddUnique(RootOf[Index]);
		}

		if (MemberRoots.IsEmpty())
		{
			continue;
		}
		// Only the biggest group of clusters close together, a member far away stays out of the box
		TArray<int32> Group;
		Group.SetNum(MemberRoots.Num());
		for (int32 Root = 0; Root < MemberRoots.Num(); ++Root)
		{
			Group[Root] = Root;
		}
		for (bool bMerged = true; bMerged;)
		{
			bMerged = false;
			for (int32 A = 0; A < MemberRoots.Num(); ++A)
			{
				for (int32 B = A + 1; B < MemberRoots.Num(); ++B)
				{
					const FNode& NodeA = Nodes[MemberRoots[A]];
					const FNode& NodeB = Nodes[MemberRoots[B]];
					const FIntRect RectA(NodeA.Position + NodeA.BlockMin - FIntPoint(300, 300), NodeA.Position + NodeA.BlockMax + FIntPoint(300, 300));
					const FIntRect RectB(NodeB.Position + NodeB.BlockMin, NodeB.Position + NodeB.BlockMax);
					if (Group[A] != Group[B] && RectA.Intersect(RectB))
					{
						const int32 Old = Group[B];
						for (int32& Id : Group)
						{
							Id = Id == Old ? Group[A] : Id;
						}
						bMerged = true;
					}
				}
			}
		}
		TArray<int32> Weight;
		Weight.Init(0, MemberRoots.Num());
		for (const int32 Index : Members)
		{
			++Weight[Group[MemberRoots.IndexOfByKey(RootOf[Index])]];
		}
		int32 Best = 0;
		FMath::Max(Weight, &Best);
		TArray<int32> Kept;
		for (int32 Root = 0; Root < MemberRoots.Num(); ++Root)
		{
			if (Group[Root] == Best)
			{
				Kept.Add(MemberRoots[Root]);
			}
		}
		MemberRoots = Kept;
	}
	const auto CommentBox = [&Nodes, &RootOf, &CommentRoots, Count](int32 CommentIndex, FIntRect& OutBox)
	{
		bool bAny = false;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (CommentRoots[CommentIndex].Contains(RootOf[Index]))
			{
				const FIntPoint Min = Nodes[RootOf[Index]].Position + Nodes[Index].Local;
				const FIntRect Rect(Min, Min + Nodes[Index].Size);
				OutBox = bAny ? FIntRect(OutBox.Min.ComponentMin(Rect.Min), OutBox.Max.ComponentMax(Rect.Max)) : Rect;
				bAny = true;
			}
		}
		OutBox = FIntRect(OutBox.Min - FIntPoint(30, 45), OutBox.Max + FIntPoint(30, 30));
		return bAny;
	};

	// Comments keep the reading order they had: a later one whose box crosses an earlier one moves
	// its clusters below it. Nested comments and comments sharing a cluster stay as they are
	TArray<int32> CommentOrder;
	for (int32 CommentIndex = 0; CommentIndex < Comments.Num(); ++CommentIndex)
	{
		if (!CommentRoots[CommentIndex].IsEmpty())
		{
			CommentOrder.Add(CommentIndex);
		}
	}
	CommentOrder.StableSort([&Comments](int32 A, int32 B)
	{
		return Comments[A]->NodePosY != Comments[B]->NodePosY ? Comments[A]->NodePosY < Comments[B]->NodePosY : Comments[A]->NodePosX < Comments[B]->NodePosX;
	});
	for (int32 Pass = 0; Pass < 4; ++Pass)
	{
		bool bMoved = false;
		for (int32 Earlier = 0; Earlier < CommentOrder.Num(); ++Earlier)
		{
			for (int32 Later = Earlier + 1; Later < CommentOrder.Num(); ++Later)
			{
				const TArray<int32>& EarlierRoots = CommentRoots[CommentOrder[Earlier]];
				const TArray<int32>& LaterRoots = CommentRoots[CommentOrder[Later]];
				if (EarlierRoots.ContainsByPredicate([&LaterRoots](int32 Root) { return LaterRoots.Contains(Root); }))
				{
					continue;
				}
				FIntRect EarlierBox;
				FIntRect LaterBox;
				CommentBox(CommentOrder[Earlier], EarlierBox);
				CommentBox(CommentOrder[Later], LaterBox);
				if (!EarlierBox.Intersect(LaterBox) || LaterBox.Min.X >= EarlierBox.Max.X || EarlierBox.Min.X >= LaterBox.Max.X)
				{
					continue;
				}
				const int32 Shift = EarlierBox.Max.Y + 60 - LaterBox.Min.Y;
				for (const int32 Root : LaterRoots)
				{
					Nodes[Root].Position.Y += Shift;
				}
				bMoved = true;
			}
		}
		if (!bMoved)
		{
			break;
		}
	}

	// A comment box over other nodes moves them and everything below them under the box
	TArray<int32> Shifts;
	Shifts.Init(0, Comments.Num());
	for (int32 Pass = 0; Pass < 8; ++Pass)
	{
		bool bMoved = false;
		for (int32 CommentIndex = 0; CommentIndex < Comments.Num(); ++CommentIndex)
		{
			// Two comments with their nodes mixed would push each other down forever
			FIntRect Box;
			if (Shifts[CommentIndex] >= 2 || !CommentBox(CommentIndex, Box))
			{
				continue;
			}
			// A cluster reaching in from above moves the comment down, other nodes in the box move under it
			const int32 MembersTop = Box.Min.Y + 45;
			int32 Top = MAX_int32;
			int32 AboveBottom = MIN_int32;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				const FNode& Root = Nodes[RootOf[Index]];
				const FIntPoint Min = Root.Position + Nodes[Index].Local;
				if (!CommentRoots[CommentIndex].Contains(RootOf[Index]) && Min.X < Box.Max.X && Box.Min.X < Min.X + Nodes[Index].Size.X && Min.Y < Box.Max.Y && Box.Min.Y < Min.Y + Nodes[Index].Size.Y)
				{
					const int32 ClusterTop = Root.Position.Y + Root.BlockMin.Y;
					const int32 ClusterBottom = Root.Position.Y + Root.BlockMax.Y;
					if (ClusterTop < MembersTop - 40 && ClusterBottom < Box.Max.Y)
					{
						AboveBottom = FMath::Max(AboveBottom, ClusterBottom);
					}
					else
					{
						Top = FMath::Min(Top, ClusterTop);
					}
				}
			}
			if (Top == MAX_int32 && AboveBottom == MIN_int32)
			{
				continue;
			}
			// Clusters a little above the top go too, they share a row with it
			const bool bAbove = Top == MAX_int32;
			const int32 Shift = bAbove ? AboveBottom + 60 - Box.Min.Y : Box.Max.Y + 30 - Top;
			const int32 From = bAbove ? MembersTop : Top;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				if (RootOf[Index] == Index && (bAbove || !CommentRoots[CommentIndex].Contains(Index)) && Nodes[Index].Position.Y + Nodes[Index].BlockMin.Y >= From - 40)
				{
					Nodes[Index].Position.Y += Shift;
				}
			}
			bMoved = true;
			++Shifts[CommentIndex];
		}
		if (!bMoved)
		{
			break;
		}
	}

	// Members take their place from the root of their cluster
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FIntPoint Position = Nodes[RootOf[Index]].Position + Nodes[Index].Local;
		UEdGraphNode* GraphNode = Nodes[Index].Graph;
		GraphNode->Modify();
		GraphNode->NodePosX = Position.X;
		GraphNode->NodePosY = Position.Y;
		Sizes.Add(GraphNode, Nodes[Index].Size);
	}

	// Comment boxes wrap their members again
	for (int32 CommentIndex = 0; CommentIndex < Comments.Num(); ++CommentIndex)
	{
		FIntRect Box;
		if (CommentBox(CommentIndex, Box))
		{
			Comments[CommentIndex]->Modify();
			Comments[CommentIndex]->SetBounds(FSlateRect(Box.Min.X, Box.Min.Y, Box.Max.X, Box.Max.Y));
		}
	}
	return Sizes;
}
