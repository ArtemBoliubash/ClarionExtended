// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonSoundCueScript.h"
#include "Tools/ClaireonPropertyText.h"
#include "ClaireonNameResolver.h"

#include "EdGraph/EdGraph.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundNode.h"
#include "SoundCueGraph/SoundCueGraphNode.h"

FClaireonSoundCueScript::FClaireonSoundCueScript(USoundCue* InCue)
	: Cue(InCue)
{
}

FString FClaireonSoundCueScript::Write() const
{
	FString Out = FClaireonPropertyText::Write(Cue, FString());
	Out += TEXT("Output\n");
	TSet<const USoundNode*> Written;
	if (Cue->FirstNode)
	{
		WriteNode(Cue->FirstNode, TEXT("  "), INDEX_NONE, Written, Out);
	}
	for (const bool bTops : { true, false })
	{
		for (const USoundNode* Node : Cue->AllNodes)
		{
			const bool bTop = Node && !Cue->AllNodes.ContainsByPredicate([Node](const USoundNode* Each) { return Each && Each->ChildNodes.Contains(Node); });
			if (Node && !Written.Contains(Node) && (bTop || !bTops))
			{
				Out += TEXT("# not connected\n");
				WriteNode(Node, FString(), INDEX_NONE, Written, Out);
			}
		}
	}
	return Out;
}

void FClaireonSoundCueScript::WriteNode(const USoundNode* Node, const FString& Indent, int32 Input, TSet<const USoundNode*>& Written, FString& Out) const
{
	Written.Add(Node);
	const FString Deeper = Indent + TEXT("  ");
	Out += FString::Printf(TEXT("%s%s #%s%s\n"), *Indent, *Node->GetClass()->GetName(), *ShortId(Node), Input == INDEX_NONE ? TEXT("") : *FString::Printf(TEXT(" at %d"), Input));
	Out += FClaireonPropertyText::Write(Node, Deeper);
	bool bGap = false;
	for (int32 Index = 0; Index < Node->ChildNodes.Num(); ++Index)
	{
		const USoundNode* Child = Node->ChildNodes[Index];
		if (!Child)
		{
			bGap = true;
		}
		else if (Written.Contains(Child))
		{
			Out += FString::Printf(TEXT("%sInput[%d] <- #%s\n"), *Deeper, Index, *ShortId(Child));
		}
		else
		{
			WriteNode(Child, Deeper, bGap ? Index : INDEX_NONE, Written, Out);
		}
	}
}

FString FClaireonSoundCueScript::ShortId(const USoundNode* Node) const
{
	const FString Full = Node->GraphNode ? Node->GraphNode->NodeGuid.ToString(EGuidFormats::DigitsLower) : Node->GetName();
	int32 Length = 4;
	for (const USoundNode* Other : Cue->AllNodes)
	{
		while (Other && Other->GraphNode && Other != Node && Length < 32 && Other->GraphNode->NodeGuid.ToString(EGuidFormats::DigitsLower).StartsWith(Full.Left(Length)))
		{
			++Length;
		}
	}
	return Full.Left(Length);
}

USoundNode* FClaireonSoundCueScript::FindNode(const FString& Id, FString& OutError) const
{
	if (USoundNode* const* Named = Names.Find(Id))
	{
		return *Named;
	}
	USoundNode* Found = nullptr;
	for (USoundNode* Node : Cue->AllNodes)
	{
		if (Id.Len() < 4 || !Node || !Node->GraphNode || !Node->GraphNode->NodeGuid.ToString(EGuidFormats::DigitsLower).StartsWith(Id))
		{
			continue;
		}
		if (Found)
		{
			OutError = FString::Printf(TEXT("ambiguous node reference '#%s', write more characters of the id"), *Id);
			return nullptr;
		}
		Found = Node;
	}
	if (!Found)
	{
		OutError = FString::Printf(TEXT("node reference '#%s' not found, soundcue_get_text shows the ids"), *Id);
	}
	return Found;
}

bool FClaireonSoundCueScript::Run(const FString& Script, FString& OutError)
{
	Cue->SoundCueGraph->Modify();
	UObject* const Output = Cue;
	const auto IsLinkLine = [](const FString& Line) { return FClaireonTreeText::IsLink(Line) || FClaireonTreeText::IsOutLink(Line); };
	const bool bNodes = FClaireonTreeText::Run<UObject*>(Script,
		[this](const FClaireonTreeText::FNodeLine& Line, UObject* const* Above, UObject*& OutNode, FString& Error)
		{
			const bool bOk = RunNodeLine(Line, Above ? *Above : nullptr, OutNode, Error);
			LineNodes.Add(OutNode);
			return bOk;
		},
		[this, &IsLinkLine](UObject* const& Node, const FString& Line, FString& Error)
		{
			return !IsLinkLine(Line) || RunLinkLine(Node, Line, Error);
		},
		[this](const FString& Id, FString& Error)
		{
			USoundNode* Node = FindNode(Id, Error);
			if (!Node)
			{
				return false;
			}
			Detach(Node);
			Node->GraphNode->Modify();
			Node->GraphNode->BreakAllNodeLinks();
			Cue->SoundCueGraph->RemoveNode(Node->GraphNode);
			Cue->AllNodes.Remove(Node);
			NewNodes.Remove(Node);
			Moved.Remove(Node);
			++Removed;
			return true;
		}, OutError, &Output);
	if (!bNodes)
	{
		return false;
	}

	// An input that is added puts a default into the arrays of its node, so values come after all inputs are there
	int32 NodeLine = 0;
	return FClaireonTreeText::Run<UObject*>(Script,
		[this, &NodeLine](const FClaireonTreeText::FNodeLine& Line, UObject* const* Above, UObject*& OutNode, FString& Error)
		{
			OutNode = LineNodes[NodeLine++];
			return true;
		},
		[this, &IsLinkLine](UObject* const& Node, const FString& Line, FString& Error)
		{
			if (IsLinkLine(Line))
			{
				return true;
			}
			++ValuesSet;
			Node->Modify();
			return FClaireonPropertyText::Apply(Node, Line, Error);
		},
		[](const FString& Id, FString& Error) { return true; }, OutError, &Output);
}

bool FClaireonSoundCueScript::RunNodeLine(const FClaireonTreeText::FNodeLine& Line, UObject* Above, UObject*& OutNode, FString& OutError)
{
	if (Line.Class == TEXT("Output"))
	{
		OutNode = Cue;
		return true;
	}
	FString Missing;
	USoundNode* Node = Line.Id.IsEmpty() ? nullptr : FindNode(Line.Id, Missing);
	if (!Node && Line.Class.IsEmpty())
	{
		OutError = Missing;
		return false;
	}
	if (!Node)
	{
		// 'Class #id' of a cue that is not this one makes a new node
		ClaireonNameResolver::FNameResolveResult Found;
		ClaireonNameResolver::FNameResolveResult Short;
		UClass* Class = ClaireonNameResolver::ResolveClassName(Line.Class, USoundNode::StaticClass(), Found);
		Class = Class ? Class : ClaireonNameResolver::ResolveClassName(TEXT("SoundNode") + Line.Class, USoundNode::StaticClass(), Short);
		if (!Class || Class->HasAnyClassFlags(CLASS_Abstract))
		{
			OutError = FString::Printf(TEXT("node class '%s' not found: %s"), *Line.Class, Class ? TEXT("it is abstract") : *Found.Error);
			return false;
		}
		Node = Cue->ConstructSoundNode<USoundNode>(Class, /*bSelectNewNode=*/false);
		while (Node->ChildNodes.Num() < Node->GetMinChildNodes())
		{
			Node->InsertChildNode(Node->ChildNodes.Num());
		}
		NewNodes.Add(Node);
		Moved.Add(Node);
		for (const FString& Name : { Line.Name, Line.Id })
		{
			if (!Name.IsEmpty())
			{
				Names.Add(Name, Node);
			}
		}
	}
	OutNode = Node;
	const USoundNode* Parent = Cast<USoundNode>(Above);
	const bool bThere = !Above || (Parent ? Parent->ChildNodes.Contains(Node) && (Line.Index == INDEX_NONE || Parent->ChildNodes.Find(Node) == Line.Index) : Cue->FirstNode == Node);
	if (bThere)
	{
		return true;
	}
	Moved.Add(Node);
	if (Parent && (Node == Parent || IsUnder(Parent, Node)))
	{
		OutError = FString::Printf(TEXT("cannot connect: '%s' would play itself"), *Node->GetClass()->GetName());
		return false;
	}
	Detach(Node);
	return Connect(Above, Node, Line.Index, OutError);
}

bool FClaireonSoundCueScript::RunLinkLine(UObject* Node, const FString& Line, FString& OutError)
{
	FString Input;
	FString Source;
	USoundNode* Above = Cast<USoundNode>(Node);
	Line.Split(TEXT("<-"), &Input, &Source);
	Input.TrimStartAndEndInline();
	Source.TrimStartAndEndInline();
	if (!Above || !Input.StartsWith(TEXT("Input[")) || (Source != TEXT("None") && !Source.StartsWith(TEXT("#"))))
	{
		OutError = FString::Printf(TEXT("'%s' is not expected here, a link under a node is 'Input[1] <- #id' or 'Input[1] <- None'"), *Line);
		return false;
	}
	const int32 Index = FCString::Atoi(*Input.Mid(6));
	Above->Modify();
	if (Above->ChildNodes.IsValidIndex(Index))
	{
		Above->ChildNodes[Index] = nullptr;
	}
	if (Source == TEXT("None"))
	{
		return true;
	}
	USoundNode* Child = FindNode(Source.Mid(1), OutError);
	if (!Child)
	{
		return false;
	}
	if (Child == Above || IsUnder(Above, Child))
	{
		OutError = FString::Printf(TEXT("cannot connect: '%s' would play itself"), *Child->GetClass()->GetName());
		return false;
	}
	return Connect(Above, Child, Index, OutError);
}

bool FClaireonSoundCueScript::Connect(UObject* Above, USoundNode* Node, int32 Index, FString& OutError)
{
	USoundNode* Parent = Cast<USoundNode>(Above);
	if (!Parent)
	{
		Cue->FirstNode = Node;
		return true;
	}
	Parent->Modify();
	int32 Input = Index == INDEX_NONE ? Parent->ChildNodes.Find(nullptr) : Index;
	Input = Input == INDEX_NONE ? Parent->ChildNodes.Num() : Input;
	const bool bTaken = Parent->ChildNodes.IsValidIndex(Input) && Parent->ChildNodes[Input];
	if ((bTaken && Parent->ChildNodes.Num() >= Parent->GetMaxChildNodes()) || Input >= Parent->GetMaxChildNodes())
	{
		OutError = FString::Printf(TEXT("cannot connect: '%s' has no free input, it takes %d"), *Parent->GetClass()->GetName(), Parent->GetMaxChildNodes());
		return false;
	}
	if (bTaken)
	{
		Parent->InsertChildNode(Input);
	}
	while (Parent->ChildNodes.Num() <= Input)
	{
		Parent->InsertChildNode(Parent->ChildNodes.Num());
	}
	Parent->ChildNodes[Input] = Node;
	return true;
}

void FClaireonSoundCueScript::Detach(USoundNode* Node)
{
	Cue->FirstNode = Cue->FirstNode == Node ? nullptr : Cue->FirstNode.Get();
	for (USoundNode* Parent : Cue->AllNodes)
	{
		for (int32 Index = Parent ? Parent->ChildNodes.Num() - 1 : INDEX_NONE; Index >= 0; --Index)
		{
			if (Parent->ChildNodes[Index] == Node)
			{
				Parent->Modify();
				Parent->ChildNodes[Index] = nullptr;
				if (Parent->GetMaxChildNodes() > 1 && Parent->ChildNodes.Num() > Parent->GetMinChildNodes())
				{
					Parent->RemoveChildNode(Index);
				}
			}
		}
	}
}

bool FClaireonSoundCueScript::IsUnder(const USoundNode* Node, const USoundNode* Top) const
{
	return Top->ChildNodes.ContainsByPredicate([this, Node](const USoundNode* Child) { return Child && (Child == Node || IsUnder(Node, Child)); });
}

void FClaireonSoundCueScript::Place(USoundNode* Node, const UEdGraphNode* Right, int32 Row)
{
	UEdGraphNode* Placed = Node->GraphNode;
	const auto Width = [](const UEdGraphNode* Each) { const USoundCueGraphNode* Cued = Cast<USoundCueGraphNode>(Each); return Cued ? FMath::Max(Cued->EstimateNodeWidth(), 160) : 160; };
	const auto Height = [](const UEdGraphNode* Each) { return 80 + Each->Pins.Num() * 26; };
	Placed->Modify();
	Placed->NodePosX = Right->NodePosX - Width(Placed) - 90;
	Placed->NodePosY = Right->NodePosY + Row * 140;
	// Down until nothing is in the way
	for (bool bFree = false; !bFree;)
	{
		bFree = true;
		for (const UEdGraphNode* Other : Cue->SoundCueGraph->Nodes)
		{
			const USoundCueGraphNode* Cued = Cast<USoundCueGraphNode>(Other);
			const bool bWaits = Cued && Moved.Contains(Cued->SoundNode);
			if (Other && Other != Placed && !bWaits && Placed->NodePosX < Other->NodePosX + Width(Other) + 20 && Other->NodePosX < Placed->NodePosX + Width(Placed) + 20
				&& Placed->NodePosY < Other->NodePosY + Height(Other) + 20 && Other->NodePosY < Placed->NodePosY + Height(Placed) + 20)
			{
				Placed->NodePosY = Other->NodePosY + Height(Other) + 20;
				bFree = false;
			}
		}
	}
	Moved.Remove(Node);
}

void FClaireonSoundCueScript::Finish()
{
	UEdGraph* Graph = Cue->SoundCueGraph;
	const UEdGraphNode* Output = nullptr;
	for (UEdGraphNode* EdNode : Graph->Nodes)
	{
		const USoundCueGraphNode* Node = Cast<USoundCueGraphNode>(EdNode);
		Output = Node ? Output : EdNode;
		// The engine adds pins with inputs, but does not take them away and leaves old links
		if (Node && Node->SoundNode && Node->GetInputCount() != Node->SoundNode->ChildNodes.Num())
		{
			EdNode->Modify();
			EdNode->ReconstructNode();
		}
		for (UEdGraphPin* Pin : EdNode->Pins)
		{
			Pin->BreakAllPinLinks();
		}
	}
	Cue->LinkGraphNodesFromSoundNodes();

	// Parents first, so a new branch grows to the left from its place
	if (Cue->FirstNode && Moved.Contains(Cue->FirstNode) && Output)
	{
		Place(Cue->FirstNode, Output, 0);
	}
	// Nodes that play into nothing
	for (USoundNode* Node : Moved.Array())
	{
		if (Output && !Cue->AllNodes.ContainsByPredicate([Node](const USoundNode* Each) { return Each && Each->ChildNodes.Contains(Node); }))
		{
			Place(Node, Output, 2);
		}
	}
	for (int32 Pass = 0; Pass < Cue->AllNodes.Num() && !Moved.IsEmpty(); ++Pass)
	{
		for (const USoundNode* Parent : Cue->AllNodes)
		{
			for (int32 Row = 0; Parent && !Moved.Contains(Parent) && Row < Parent->ChildNodes.Num(); ++Row)
			{
				if (Parent->ChildNodes[Row] && Moved.Contains(Parent->ChildNodes[Row]))
				{
					Place(Parent->ChildNodes[Row], Parent->GraphNode, Row);
				}
			}
		}
	}
	Graph->NotifyGraphChanged();
	Cue->PostEditChange();
}

FString FClaireonSoundCueScript::Report() const
{
	FString Out = FString::Printf(TEXT("%d node(s) added, %d value(s) set, %d node(s) removed"), NewNodes.Num(), ValuesSet, Removed);
	for (USoundNode* Node : NewNodes)
	{
		const FString* Name = Names.FindKey(Node);
		Out += FString::Printf(TEXT("\n%s #%s"), Name ? **Name : *Node->GetClass()->GetName(), *ShortId(Node));
	}
	return Out;
}
