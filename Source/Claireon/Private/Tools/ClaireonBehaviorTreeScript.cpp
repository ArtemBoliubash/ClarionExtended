// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonBehaviorTreeScript.h"
#include "Tools/ClaireonBehaviorTreeHelpers.h"
#include "Tools/ClaireonPropertyText.h"
#include "ClaireonNameResolver.h"
#include "Layout/ClaireonBehaviorTreeLayout.h"

#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/BTNode.h"
#include "BehaviorTreeGraph.h"
#include "BehaviorTreeGraphNode.h"
#include "BehaviorTreeGraphNode_Decorator.h"
#include "BehaviorTreeGraphNode_Root.h"
#include "BehaviorTreeGraphNode_Service.h"

FClaireonBehaviorTreeScript::FClaireonBehaviorTreeScript(UBehaviorTree* InTree)
	: Tree(InTree)
{
	FString Error;
	Graph = ClaireonBehaviorTreeHelpers::GetBTGraph(Tree, Error);
}

FString FClaireonBehaviorTreeScript::Write() const
{
	FString Out;
	if (const UBehaviorTreeGraphNode* Root = ClaireonBehaviorTreeHelpers::FindRootGraphNode(Graph))
	{
		WriteNode(Root, FString(), Out);
	}
	// Nodes that hang on nothing do not run, but they are in the asset
	for (const UEdGraphNode* EdNode : Graph->Nodes)
	{
		const UBehaviorTreeGraphNode* Node = Cast<UBehaviorTreeGraphNode>(EdNode);
		if (Node && !Node->IsA<UBehaviorTreeGraphNode_Root>() && !Node->IsSubNode() && !FClaireonBehaviorTreeLayout::Parent(Node))
		{
			Out += TEXT("# not connected\n");
			WriteNode(Node, FString(), Out);
		}
	}
	return Out;
}

void FClaireonBehaviorTreeScript::WriteNode(const UBehaviorTreeGraphNode* Node, const FString& Indent, FString& Out) const
{
	const bool bRoot = Node->IsA<UBehaviorTreeGraphNode_Root>();
	const FString Deeper = Indent + TEXT("  ");
	if (bRoot)
	{
		const UBlackboardData* Blackboard = Tree->BlackboardAsset;
		Out += FString::Printf(TEXT("Root\n%sBlackboardAsset = %s\n"), *Deeper, Blackboard ? *Blackboard->GetPathName() : TEXT("None"));
	}
	else
	{
		const FString Class = Node->NodeInstance ? Node->NodeInstance->GetClass()->GetName() : Node->GetNodeTitle(ENodeTitleType::ListView).ToString().Replace(TEXT(" "), TEXT(""));
		Out += FString::Printf(TEXT("%s%s%s #%s\n"), *Indent, Node->IsSubNode() ? TEXT("@") : TEXT(""), *Class, *ShortId(Node));
		if (Node->NodeInstance)
		{
			Out += FClaireonPropertyText::Write(Node->NodeInstance, Deeper);
		}
	}
	for (const UAIGraphNode* SubNode : Node->SubNodes)
	{
		if (const UBehaviorTreeGraphNode* Part = Cast<UBehaviorTreeGraphNode>(SubNode))
		{
			WriteNode(Part, Deeper, Out);
		}
	}
	for (const UBehaviorTreeGraphNode* Child : FClaireonBehaviorTreeLayout::Children(Node))
	{
		WriteNode(Child, Deeper, Out);
	}
}

TArray<UBehaviorTreeGraphNode*> FClaireonBehaviorTreeScript::AllNodes() const
{
	TArray<UBehaviorTreeGraphNode*> Out;
	for (UEdGraphNode* EdNode : Graph->Nodes)
	{
		if (UBehaviorTreeGraphNode* Node = Cast<UBehaviorTreeGraphNode>(EdNode))
		{
			Out.AddUnique(Node);
			for (UAIGraphNode* SubNode : Node->SubNodes)
			{
				if (UBehaviorTreeGraphNode* Part = Cast<UBehaviorTreeGraphNode>(SubNode))
				{
					Out.AddUnique(Part);
				}
			}
		}
	}
	return Out;
}

FString FClaireonBehaviorTreeScript::ShortId(const UBehaviorTreeGraphNode* Node) const
{
	const FString Full = Node->NodeGuid.ToString(EGuidFormats::DigitsLower);
	int32 Length = 4;
	for (const UBehaviorTreeGraphNode* Other : AllNodes())
	{
		while (Other != Node && Length < 32 && Other->NodeGuid.ToString(EGuidFormats::DigitsLower).StartsWith(Full.Left(Length)))
		{
			++Length;
		}
	}
	return Full.Left(Length);
}

UBehaviorTreeGraphNode* FClaireonBehaviorTreeScript::FindNode(const FString& Id, FString& OutError) const
{
	if (UBehaviorTreeGraphNode* const* Named = Names.Find(Id))
	{
		return *Named;
	}
	UBehaviorTreeGraphNode* Found = nullptr;
	const FString Digits = Id.Replace(TEXT("-"), TEXT(""));
	for (UBehaviorTreeGraphNode* Node : AllNodes())
	{
		if (Digits.Len() < 4 || !Node->NodeGuid.ToString(EGuidFormats::DigitsLower).StartsWith(Digits))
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
		OutError = FString::Printf(TEXT("node reference '#%s' not found, behaviortree_get_text shows the ids"), *Id);
	}
	return Found;
}

bool FClaireonBehaviorTreeScript::Run(const FString& Script, FString& OutError)
{
	struct FLevel
	{
		int32 Indent = 0;
		UBehaviorTreeGraphNode* Node = nullptr;
	};
	// An update sorts children by position, new nodes have none before Finish
	Graph->LockUpdates();
	TArray<FLevel> Levels;
	TArray<FString> Lines;
	Script.ParseIntoArrayLines(Lines, false);
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		const FString Line = FClaireonPropertyText::CleanLine(Lines[Index].Replace(TEXT("\t"), TEXT("    ")));
		const FString Text = Line.TrimStart();
		if (Text.IsEmpty())
		{
			continue;
		}
		const int32 Indent = Line.Len() - Text.Len();
		while (Levels.Num() > 0 && Levels.Last().Indent >= Indent)
		{
			Levels.Pop();
		}
		UBehaviorTreeGraphNode* Above = Levels.Num() > 0 ? Levels.Last().Node : nullptr;

		FString Error;
		bool bOk = false;
		if (Text.StartsWith(TEXT("del #")))
		{
			UBehaviorTreeGraphNode* Node = FindNode(Text.Mid(5).TrimEnd(), Error);
			bOk = Node != nullptr;
			if (Node)
			{
				Remove(Node);
			}
		}
		else if (Text.StartsWith(TEXT("del ")) || FClaireonPropertyText::IsAssignment(Text))
		{
			bOk = Above && RunPropertyLine(Above, Text, Error);
			Error = Above ? Error : TEXT("a value line has to be indented under its node");
		}
		else
		{
			TArray<FString> Words;
			Text.ParseIntoArrayWS(Words);
			UBehaviorTreeGraphNode* Node = nullptr;
			bOk = RunNodeLine(Words, Above, Node, Error);
			Levels.Add({ Indent, Node });
		}
		if (!bOk)
		{
			OutError = FString::Printf(TEXT("script line %d: %s"), Index + 1, *Error);
			return false;
		}
	}
	return true;
}

bool FClaireonBehaviorTreeScript::RunNodeLine(const TArray<FString>& Words, UBehaviorTreeGraphNode* Above, UBehaviorTreeGraphNode*& OutNode, FString& OutError)
{
	FString Class;
	FString Name;
	FString Id;
	int32 Index = INDEX_NONE;
	for (int32 Word = 0; Word < Words.Num(); ++Word)
	{
		if (Words[Word] == TEXT("as") && Words.IsValidIndex(Word + 1))
		{
			Name = Words[++Word].Replace(TEXT("#"), TEXT(""));
		}
		else if (Words[Word] == TEXT("at") && Words.IsValidIndex(Word + 1) && Words[Word + 1].IsNumeric())
		{
			Index = FCString::Atoi(*Words[++Word]);
		}
		else if (Words[Word].StartsWith(TEXT("#")))
		{
			Id = Words[Word].Mid(1);
		}
		else if (Class.IsEmpty())
		{
			Class = Words[Word].Replace(TEXT("@"), TEXT(""));
		}
		else
		{
			OutError = FString::Printf(TEXT("'%s' is not expected here, a node line is 'Class', 'Class as name at 0' or '#id'"), *Words[Word]);
			return false;
		}
	}

	if (Class.Equals(TEXT("Root"), ESearchCase::IgnoreCase))
	{
		OutNode = ClaireonBehaviorTreeHelpers::FindRootGraphNode(Graph);
		OutError = TEXT("the tree has no root node");
		return OutNode != nullptr;
	}
	if (!Id.IsEmpty())
	{
		OutNode = FindNode(Id, OutError);
		if (!OutNode || !Above)
		{
			return OutNode != nullptr;
		}
		const UBehaviorTreeGraphNode* Old = OutNode->IsSubNode() ? Cast<UBehaviorTreeGraphNode>(OutNode->ParentNode) : FClaireonBehaviorTreeLayout::Parent(OutNode);
		return (Old == Above && Index == INDEX_NONE) || Attach(OutNode, Above, Index, OutError);
	}
	if (!Above)
	{
		OutError = TEXT("a new node has to be indented under its parent, 'Root' or '#id'");
		return false;
	}

	ClaireonNameResolver::FNameResolveResult Found;
	UClass* NodeClass = ClaireonNameResolver::ResolveClassName(Class, UBTNode::StaticClass(), Found);
	if (!NodeClass)
	{
		OutError = FString::Printf(TEXT("node class '%s' not found: %s"), *Class, *Found.Error);
		return false;
	}
	OutNode = ClaireonBehaviorTreeHelpers::CreateGraphNodeForClass(Graph, NodeClass, FVector2D(Above->NodePosX, Above->NodePosY), OutError);
	if (!OutNode || !Attach(OutNode, Above, Index, OutError))
	{
		return false;
	}
	NewNodes.Add(OutNode);
	if (!Name.IsEmpty())
	{
		Names.Add(Name, OutNode);
	}
	return true;
}

bool FClaireonBehaviorTreeScript::Attach(UBehaviorTreeGraphNode* Node, UBehaviorTreeGraphNode* Above, int32 Index, FString& OutError)
{
	const bool bDecorator = Node->IsA<UBehaviorTreeGraphNode_Decorator>();
	if (!bDecorator && !Node->IsA<UBehaviorTreeGraphNode_Service>())
	{
		if (Above->IsSubNode())
		{
			OutError = FString::Printf(TEXT("cannot connect: '%s' is a service or a decorator, nodes go under tasks and composites"), *Above->GetNodeTitle(ENodeTitleType::ListView).ToString());
			return false;
		}
		Moved.Add(Node);
		return ClaireonBehaviorTreeHelpers::ConnectNodes(Above, Node, Index, OutError);
	}
	if (Above->IsSubNode() || Above->IsA<UBehaviorTreeGraphNode_Root>())
	{
		OutError = TEXT("cannot connect: services and decorators go under a task or a composite");
		return false;
	}
	if (UAIGraphNode* Old = Node->ParentNode)
	{
		// The engine gives a new id to an attached node, a moved one keeps its own
		const FGuid Id = Node->NodeGuid;
		Old->RemoveSubNode(Node);
		Above->AddSubNode(Node, Graph);
		Node->NodeGuid = Id;
	}
	else
	{
		ClaireonBehaviorTreeHelpers::AttachSubNode(Above, Node, Graph);
	}
	if (Index != INDEX_NONE)
	{
		auto& Row = bDecorator ? Above->Decorators : Above->Services;
		Row.RemoveSingle(Node);
		Row.Insert(Node, FMath::Clamp(Index, 0, Row.Num()));
	}
	Grown.Add(Above);
	return true;
}

bool FClaireonBehaviorTreeScript::RunPropertyLine(UBehaviorTreeGraphNode* Node, const FString& Line, FString& OutError)
{
	UObject* Target = Node->IsA<UBehaviorTreeGraphNode_Root>() ? Node : Node->NodeInstance.Get();
	if (!Target)
	{
		OutError = TEXT("this node has no properties of its own");
		return false;
	}
	Target->Modify();
	if (!FClaireonPropertyText::Apply(Target, Line, OutError))
	{
		return false;
	}
	++ValuesSet;

	FString Name;
	FString Value;
	const FStructProperty* Selector = Line.Split(TEXT("="), &Name, &Value) ? FindFProperty<FStructProperty>(Target->GetClass(), *Name.TrimEnd()) : nullptr;
	const UBlackboardData* Blackboard = Tree->BlackboardAsset;
	if (Blackboard && Selector && Selector->Struct == FBlackboardKeySelector::StaticStruct())
	{
		const FName Key = Selector->ContainerPtrToValuePtr<FBlackboardKeySelector>(Target)->SelectedKeyName;
		if (!Key.IsNone() && Blackboard->GetKeyID(Key) == FBlackboard::InvalidKey)
		{
			TArray<FString> Keys;
			for (const UBlackboardData* Data = Blackboard; Data; Data = Data->Parent)
			{
				for (const FBlackboardEntry& Entry : Data->Keys)
				{
					Keys.Add(Entry.EntryName.ToString());
				}
			}
			OutError = FString::Printf(TEXT("value '%s' is not a key of blackboard '%s'. Keys: %s"), *Key.ToString(), *Blackboard->GetName(), *FString::Join(Keys, TEXT(", ")));
			return false;
		}
	}
	return true;
}

void FClaireonBehaviorTreeScript::Remove(UBehaviorTreeGraphNode* Node)
{
	for (UBehaviorTreeGraphNode* Child : FClaireonBehaviorTreeLayout::Children(Node))
	{
		Remove(Child);
	}
	if (UAIGraphNode* Above = Node->IsSubNode() ? Node->ParentNode.Get() : nullptr)
	{
		Above->RemoveSubNode(Node);
	}
	else
	{
		for (UEdGraphPin* Pin : Node->Pins)
		{
			Pin->BreakAllPinLinks();
		}
		Graph->RemoveNode(Node);
	}
	NewNodes.Remove(Node);
	Moved.Remove(Node);
	Grown.Remove(Node);
	++Removed;
}

void FClaireonBehaviorTreeScript::Finish()
{
	LooseRemoved = ClaireonBehaviorTreeHelpers::RemoveLooseSubNodes(Graph);
	TSet<UBehaviorTreeGraphNode*> Created;
	for (UBehaviorTreeGraphNode* Node : NewNodes)
	{
		if (!Node->IsSubNode())
		{
			Created.Add(Node);
		}
	}
	FClaireonBehaviorTreeLayout::Place(Created, Moved, Grown);
	Graph->UnlockUpdates();
	for (const UBehaviorTreeGraphNode* Node : AllNodes())
	{
		if (UBTNode* Instance = Cast<UBTNode>(Node->NodeInstance))
		{
			Instance->InitializeFromAsset(*Tree);
		}
	}
	Graph->NotifyGraphChanged();
	Tree->MarkPackageDirty();
}

FString FClaireonBehaviorTreeScript::Report() const
{
	FString Out = FString::Printf(TEXT("%d node(s) added, %d value(s) set, %d node(s) removed"), NewNodes.Num(), ValuesSet, Removed);
	if (LooseRemoved > 0)
	{
		Out += FString::Printf(TEXT(", %d loose service or decorator copies cleaned"), LooseRemoved);
	}
	for (const UBehaviorTreeGraphNode* Node : NewNodes)
	{
		const FString* Name = Names.FindKey(const_cast<UBehaviorTreeGraphNode*>(Node));
		Out += FString::Printf(TEXT("\n%s #%s"), Name ? **Name : *Node->NodeInstance->GetClass()->GetName(), *ShortId(Node));
	}
	return Out;
}
