// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Layout/ClaireonBehaviorTreeLayout.h"
#include "BehaviorTreeGraphNode.h"
#include "EdGraph/EdGraphPin.h"

void FClaireonBehaviorTreeLayout::Place(const TSet<UBehaviorTreeGraphNode*>& Created, const TSet<UBehaviorTreeGraphNode*>& Moved, const TSet<UBehaviorTreeGraphNode*>& Grown)
{
	const TSet<UBehaviorTreeGraphNode*> Fresh = Created.Union(Moved);
	TSet<UBehaviorTreeGraphNode*> Parents;
	for (const UBehaviorTreeGraphNode* Node : Fresh)
	{
		UBehaviorTreeGraphNode* Above = Parent(Node);
		if (Above && !Created.Contains(Above))
		{
			Parents.Add(Above);
		}
	}
	for (UBehaviorTreeGraphNode* Above : Parents)
	{
		const TArray<UBehaviorTreeGraphNode*> Row = Children(Above);
		for (UBehaviorTreeGraphNode* Child : Row)
		{
			if (Created.Contains(Child))
			{
				ArrangeNew(Child, Fresh);
			}
		}
		const UBehaviorTreeGraphNode* const* Old = Row.FindByPredicate([&Fresh](UBehaviorTreeGraphNode* Child) { return !Fresh.Contains(Child); });
		if (!Old)
		{
			PutInRow(Above);
		}
		for (int32 Index = 0; Old && Index < Row.Num(); ++Index)
		{
			if (Fresh.Contains(Row[Index]))
			{
				// Right of the child before it, a new first child takes the place of the old one
				const int32 X = Index > 0 ? static_cast<int32>(Box(Row[Index - 1]).Max.X) + 50 : (*Old)->NodePosX;
				Shift(Row[Index], X - Row[Index]->NodePosX, (*Old)->NodePosY - Row[Index]->NodePosY);
			}
		}
		MakeRoom(Above);
	}
	for (UBehaviorTreeGraphNode* Node : Grown)
	{
		MakeRoom(Node);
	}
}

void FClaireonBehaviorTreeLayout::ArrangeNew(UBehaviorTreeGraphNode* Node, const TSet<UBehaviorTreeGraphNode*>& Fresh)
{
	const TArray<UBehaviorTreeGraphNode*> Row = Children(Node);
	for (UBehaviorTreeGraphNode* Child : Row)
	{
		if (!Fresh.Contains(Child))
		{
			return;
		}
		ArrangeNew(Child, Fresh);
	}
	PutInRow(Node);
}

void FClaireonBehaviorTreeLayout::PutInRow(UBehaviorTreeGraphNode* Node)
{
	const TArray<UBehaviorTreeGraphNode*> Row = Children(Node);
	if (Row.IsEmpty())
	{
		return;
	}
	const FBox2D Above = Box(Node);
	int32 X = Node->NodePosX;
	for (UBehaviorTreeGraphNode* Child : Row)
	{
		Shift(Child, X - Child->NodePosX, static_cast<int32>(Above.Max.Y) + 60 - Child->NodePosY);
		X = static_cast<int32>(Box(Child).Max.X) + 50;
	}
	SpreadChildren(Node);
	const double Middle = (Box(Row[0]).Min.X + Box(Row.Last()).Max.X) / 2;
	for (UBehaviorTreeGraphNode* Child : Row)
	{
		Shift(Child, FMath::RoundToInt32(Above.GetCenter().X - Middle), 0);
	}
}

void FClaireonBehaviorTreeLayout::MakeRoom(UBehaviorTreeGraphNode* Node)
{
	TSet<const UBehaviorTreeGraphNode*> Visited;
	for (UBehaviorTreeGraphNode* Above = Node; Above && !Visited.Contains(Above); Above = Parent(Above))
	{
		Visited.Add(Above);
		const TArray<UBehaviorTreeGraphNode*> Row = Children(Above);
		int32 Top = MAX_int32;
		for (const UBehaviorTreeGraphNode* Child : Row)
		{
			Top = FMath::Min(Top, Child->NodePosY);
		}
		const int32 Bottom = static_cast<int32>(Box(Above).Max.Y);
		if (Top < Bottom + 10)
		{
			for (UBehaviorTreeGraphNode* Child : Row)
			{
				Shift(Child, 0, Bottom + 60 - Top);
			}
		}
		SpreadChildren(Above);
	}
}

void FClaireonBehaviorTreeLayout::SpreadChildren(const UBehaviorTreeGraphNode* Node)
{
	TArray<FBox2D> Placed;
	const UBehaviorTreeGraphNode* Before = nullptr;
	for (UBehaviorTreeGraphNode* Child : Children(Node))
	{
		TArray<FBox2D> Boxes;
		CollectBoxes(Child, Boxes);
		bool bTouch = false;
		double Needed = 0;
		for (const FBox2D& Box : Boxes)
		{
			for (const FBox2D& Other : Placed)
			{
				if (Box.Min.Y < Other.Max.Y + 10 && Other.Min.Y < Box.Max.Y + 10)
				{
					bTouch |= Box.Min.X < Other.Max.X + 10;
					Needed = FMath::Max(Needed, Other.Max.X + 50 - Box.Min.X);
				}
			}
		}
		// The order on screen is the execution order
		if (Before && Child->NodePosX <= Before->NodePosX)
		{
			bTouch = true;
			Needed = FMath::Max(Needed, Before->NodePosX + 50.0 - Child->NodePosX);
		}
		if (bTouch)
		{
			Shift(Child, FMath::CeilToInt32(Needed), 0);
			Boxes.Reset();
			CollectBoxes(Child, Boxes);
		}
		Placed.Append(Boxes);
		Before = Child;
	}
}

void FClaireonBehaviorTreeLayout::Shift(UBehaviorTreeGraphNode* Node, int32 X, int32 Y)
{
	if (X == 0 && Y == 0)
	{
		return;
	}
	Node->Modify();
	Node->NodePosX += X;
	Node->NodePosY += Y;
	for (UBehaviorTreeGraphNode* Child : Children(Node))
	{
		Shift(Child, X, Y);
	}
}

void FClaireonBehaviorTreeLayout::CollectBoxes(const UBehaviorTreeGraphNode* Node, TArray<FBox2D>& Out)
{
	Out.Add(Box(Node));
	for (const UBehaviorTreeGraphNode* Child : Children(Node))
	{
		CollectBoxes(Child, Out);
	}
}

TArray<UBehaviorTreeGraphNode*> FClaireonBehaviorTreeLayout::Children(const UBehaviorTreeGraphNode* Node)
{
	TArray<UBehaviorTreeGraphNode*> Out;
	for (const UEdGraphPin* Pin : Node->Pins)
	{
		if (Pin->Direction != EGPD_Output)
		{
			continue;
		}
		for (const UEdGraphPin* Linked : Pin->LinkedTo)
		{
			if (UBehaviorTreeGraphNode* Child = Cast<UBehaviorTreeGraphNode>(Linked->GetOwningNode()))
			{
				Out.Add(Child);
			}
		}
	}
	return Out;
}

UBehaviorTreeGraphNode* FClaireonBehaviorTreeLayout::Parent(const UBehaviorTreeGraphNode* Node)
{
	for (const UEdGraphPin* Pin : Node->Pins)
	{
		if (Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() > 0)
		{
			return Cast<UBehaviorTreeGraphNode>(Pin->LinkedTo[0]->GetOwningNode());
		}
	}
	return nullptr;
}

FBox2D FClaireonBehaviorTreeLayout::Box(const UBehaviorTreeGraphNode* Node)
{
	// The real size is known only when the graph is on screen, so it comes from the text on the node
	double Width = 150;
	double Height = 20;
	const auto AddPart = [&Width, &Height](const UAIGraphNode* Part)
	{
		TArray<FString> Lines;
		Part->GetDescription().ToString().ParseIntoArrayLines(Lines);
		Width = FMath::Max(Width, Part->GetNodeTitle(ENodeTitleType::ListView).ToString().Len() * 8.0 + 80);
		for (const FString& Line : Lines)
		{
			Width = FMath::Max(Width, Line.Len() * 6.5 + 70);
		}
		Height += 34 + Lines.Num() * 15;
	};
	AddPart(Node);
	for (const UAIGraphNode* SubNode : Node->SubNodes)
	{
		if (SubNode)
		{
			AddPart(SubNode);
		}
	}
	const FVector2D Corner(Node->NodePosX, Node->NodePosY);
	return FBox2D(Corner, Corner + FVector2D(Width, Height));
}
