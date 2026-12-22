// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonEQSScript.h"
#include "Tools/ClaireonPropertyText.h"
#include "ClaireonNameResolver.h"

#include "AIGraph.h"
#include "AIGraphNode.h"
#include "EdGraph/EdGraphSchema.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryGenerator.h"
#include "EnvironmentQuery/EnvQueryOption.h"
#include "EnvironmentQuery/EnvQueryTest.h"

FClaireonEQSScript::FClaireonEQSScript(UEnvQuery* InQuery)
	: Query(InQuery)
{
	// The classes of the editor module are not exported, their base classes are
	Graph = Cast<UAIGraph>(Query->EdGraph);
	if (!Graph)
	{
		UClass* GraphClass = LoadObject<UClass>(nullptr, TEXT("/Script/EnvironmentQueryEditor.EnvironmentQueryGraph"));
		Graph = NewObject<UAIGraph>(Query, GraphClass, NAME_None, RF_Transactional);
		Query->EdGraph = Graph;
		Graph->GetSchema()->CreateDefaultNodesForGraph(*Graph);
		Graph->OnCreated();
		Graph->Initialize();
	}
	for (UEdGraphNode* Node : Graph->Nodes)
	{
		if (Node && Node->GetClass()->GetName() == TEXT("EnvironmentQueryGraphNode_Root"))
		{
			Root = Cast<UAIGraphNode>(Node);
		}
	}
	const UEdGraphPin* Pin = Root ? Root->GetOutputPin() : nullptr;
	for (const UEdGraphPin* Linked : Pin ? Pin->LinkedTo : TArray<UEdGraphPin*>())
	{
		Order.AddUnique(Cast<UAIGraphNode>(Linked->GetOwningNode()));
	}
	Order.StableSort([](const UAIGraphNode& A, const UAIGraphNode& B) { return A.NodePosX < B.NodePosX; });
}

UObject* FClaireonEQSScript::Settings(const UAIGraphNode* Node)
{
	const UEnvQueryOption* Option = Cast<UEnvQueryOption>(Node->NodeInstance);
	return Option ? Option->Generator.Get() : Node->NodeInstance.Get();
}

bool FClaireonEQSScript::IsTest(const UAIGraphNode* Node)
{
	return EnabledProperty(Node) != nullptr;
}

FBoolProperty* FClaireonEQSScript::EnabledProperty(const UAIGraphNode* Node)
{
	return FindFProperty<FBoolProperty>(Node->GetClass(), TEXT("bTestEnabled"));
}

FString FClaireonEQSScript::Write() const
{
	FString Out;
	for (const UAIGraphNode* Node : Order)
	{
		WriteNode(Node, FString(), Out);
	}
	for (const UEdGraphNode* EdNode : Graph->Nodes)
	{
		const UAIGraphNode* Node = Cast<UAIGraphNode>(EdNode);
		if (Node && Node != Root && !Order.Contains(Node) && !Node->IsSubNode())
		{
			Out += TEXT("# not connected\n");
			WriteNode(Node, FString(), Out);
		}
	}
	return Out;
}

void FClaireonEQSScript::WriteNode(const UAIGraphNode* Node, const FString& Indent, FString& Out) const
{
	const UObject* Object = Settings(Node);
	const FBoolProperty* Enabled = EnabledProperty(Node);
	const FString Deeper = Indent + TEXT("  ");
	Out += FString::Printf(TEXT("%s%s #%s\n"), *Indent, Object ? *Object->GetClass()->GetName() : TEXT("None"), *ShortId(Node));
	if (Enabled && !Enabled->GetPropertyValue_InContainer(Node))
	{
		Out += Deeper + TEXT("Enabled = False\n");
	}
	if (Object)
	{
		Out += FClaireonPropertyText::Write(Object, Deeper);
	}
	for (const UAIGraphNode* Test : Node->SubNodes)
	{
		if (Test)
		{
			WriteNode(Test, Deeper, Out);
		}
	}
}

TArray<UAIGraphNode*> FClaireonEQSScript::AllNodes() const
{
	TArray<UAIGraphNode*> Out;
	for (UEdGraphNode* EdNode : Graph->Nodes)
	{
		UAIGraphNode* Node = Cast<UAIGraphNode>(EdNode);
		if (Node && Node != Root)
		{
			Out.AddUnique(Node);
			for (UAIGraphNode* Test : Node->SubNodes)
			{
				if (Test)
				{
					Out.AddUnique(Test);
				}
			}
		}
	}
	return Out;
}

FString FClaireonEQSScript::ShortId(const UAIGraphNode* Node) const
{
	const FString Full = Node->NodeGuid.ToString(EGuidFormats::DigitsLower);
	int32 Length = 4;
	for (const UAIGraphNode* Other : AllNodes())
	{
		while (Other != Node && Length < 32 && Other->NodeGuid.ToString(EGuidFormats::DigitsLower).StartsWith(Full.Left(Length)))
		{
			++Length;
		}
	}
	return Full.Left(Length);
}

UAIGraphNode* FClaireonEQSScript::FindNode(const FString& Id, FString& OutError) const
{
	if (UAIGraphNode* const* Named = Names.Find(Id))
	{
		return *Named;
	}
	UAIGraphNode* Found = nullptr;
	for (UAIGraphNode* Node : AllNodes())
	{
		if (Id.Len() < 4 || !Node->NodeGuid.ToString(EGuidFormats::DigitsLower).StartsWith(Id))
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
		OutError = FString::Printf(TEXT("node reference '#%s' not found, eqs_get_text shows the ids"), *Id);
	}
	return Found;
}

UClass* FClaireonEQSScript::FindClass(const FString& Name, bool bTest, FString& OutError) const
{
	UClass* Base = bTest ? UEnvQueryTest::StaticClass() : UEnvQueryGenerator::StaticClass();
	ClaireonNameResolver::FNameResolveResult Found;
	ClaireonNameResolver::FNameResolveResult Short;
	UClass* Class = ClaireonNameResolver::ResolveClassName(Name, Base, Found);
	Class = Class ? Class : ClaireonNameResolver::ResolveClassName((bTest ? TEXT("EnvQueryTest_") : TEXT("EnvQueryGenerator_")) + Name, Base, Short);
	if (!Class || Class->HasAnyClassFlags(CLASS_Abstract))
	{
		OutError = FString::Printf(TEXT("%s class '%s' not found: %s"), bTest ? TEXT("test") : TEXT("generator"), *Name, Class ? TEXT("it is abstract") : *Found.Error);
		return nullptr;
	}
	return Class;
}

bool FClaireonEQSScript::Run(const FString& Script, FString& OutError)
{
	if (!Root)
	{
		OutError = TEXT("the query has no root node");
		return false;
	}
	Graph->Modify();
	Graph->LockUpdates();
	return FClaireonTreeText::Run<UAIGraphNode*>(Script,
		[this](const FClaireonTreeText::FNodeLine& Line, UAIGraphNode* const* Above, UAIGraphNode*& OutNode, FString& Error)
		{
			return RunNodeLine(Line, Above ? *Above : nullptr, OutNode, Error);
		},
		[this](UAIGraphNode* const& Node, const FString& Line, FString& Error)
		{
			return RunPropertyLine(Node, Line, Error);
		},
		[this](const FString& Id, FString& Error)
		{
			UAIGraphNode* Node = FindNode(Id, Error);
			if (Node)
			{
				Remove(Node);
			}
			return Node != nullptr;
		}, OutError);
}

bool FClaireonEQSScript::RunNodeLine(const FClaireonTreeText::FNodeLine& Line, UAIGraphNode* Above, UAIGraphNode*& OutNode, FString& OutError)
{
	if (Above && IsTest(Above))
	{
		OutError = TEXT("nothing goes under a test but its values");
		return false;
	}
	FString Missing;
	OutNode = Line.Id.IsEmpty() ? nullptr : FindNode(Line.Id, Missing);
	if (!OutNode && Line.Class.IsEmpty())
	{
		OutError = Missing;
		return false;
	}
	const bool bNew = !OutNode;
	if (bNew)
	{
		// 'Class #id' of a query that is not this one makes a new node
		UClass* Class = FindClass(Line.Class, Above != nullptr, OutError);
		if (!Class)
		{
			return false;
		}
		UClass* NodeClass = LoadObject<UClass>(nullptr, Above ? TEXT("/Script/EnvironmentQueryEditor.EnvironmentQueryGraphNode_Test") : TEXT("/Script/EnvironmentQueryEditor.EnvironmentQueryGraphNode_Option"));
		OutNode = NewObject<UAIGraphNode>(Graph, NodeClass, NAME_None, RF_Transactional);
		UAIGraphNode::UpdateNodeClassDataFrom(Class, OutNode->ClassData);
		if (!Above)
		{
			Graph->AddNode(OutNode, /*bFromUI=*/false, /*bSelectNewNode=*/false);
			OutNode->CreateNewGuid();
			OutNode->PostPlacedNewNode();
			OutNode->AllocateDefaultPins();
		}
		NewNodes.Add(OutNode);
		for (const FString& Name : { Line.Name, Line.Id })
		{
			if (!Name.IsEmpty())
			{
				Names.Add(Name, OutNode);
			}
		}
	}
	if (!bNew && Above && !IsTest(OutNode))
	{
		OutError = TEXT("cannot connect: a generator does not go under another one");
		return false;
	}

	if (IsTest(OutNode) || Above)
	{
		if (Above && OutNode->ParentNode != Above)
		{
			// The engine gives a new id to an attached node, a moved one keeps its own
			const FGuid Id = OutNode->NodeGuid;
			if (OutNode->ParentNode)
			{
				OutNode->ParentNode->Modify();
				OutNode->ParentNode->RemoveSubNode(OutNode);
			}
			Above->Modify();
			Above->AddSubNode(OutNode, Graph);
			OutNode->NodeGuid = bNew ? OutNode->NodeGuid : Id;
		}
		if (Line.Index != INDEX_NONE && OutNode->ParentNode)
		{
			TArray<TObjectPtr<UAIGraphNode>>& Tests = OutNode->ParentNode->SubNodes;
			OutNode->ParentNode->Modify();
			Tests.RemoveSingle(OutNode);
			Tests.Insert(OutNode, FMath::Clamp(Line.Index, 0, Tests.Num()));
		}
		return true;
	}
	if (bNew || Line.Index != INDEX_NONE)
	{
		Order.RemoveSingle(OutNode);
		Order.Insert(OutNode, Line.Index == INDEX_NONE ? Order.Num() : FMath::Clamp(Line.Index, 0, Order.Num()));
		Moved.Add(OutNode);
		if (UEdGraphPin* Input = OutNode->GetInputPin(); Input && Input->LinkedTo.IsEmpty())
		{
			Root->GetOutputPin()->MakeLinkTo(Input);
		}
	}
	return true;
}

bool FClaireonEQSScript::RunPropertyLine(UAIGraphNode* Node, const FString& Line, FString& OutError)
{
	FString Name;
	FString Value;
	Line.Split(TEXT("="), &Name, &Value);
	Name.TrimStartAndEndInline();
	Value.TrimStartAndEndInline();
	++ValuesSet;
	Node->Modify();
	if (Name == TEXT("Enabled") && IsTest(Node))
	{
		EnabledProperty(Node)->SetPropertyValue_InContainer(Node, Value.ToBool());
		return true;
	}
	UEnvQueryOption* Option = Cast<UEnvQueryOption>(Node->NodeInstance);
	if (Name == TEXT("Generator") && Option)
	{
		UClass* Class = FindClass(Value, false, OutError);
		if (!Class)
		{
			return false;
		}
		Option->Modify();
		Option->Generator = NewObject<UEnvQueryGenerator>(Query, Class, NAME_None, RF_Transactional);
		Option->Generator->UpdateNodeVersion();
		UAIGraphNode::UpdateNodeClassDataFrom(Class, Node->ClassData);
		return true;
	}
	UObject* Object = Settings(Node);
	if (!Object)
	{
		OutError = TEXT("the class of this node is missing, it has no properties");
		return false;
	}
	Object->Modify();
	return FClaireonPropertyText::Apply(Object, Line, OutError);
}

void FClaireonEQSScript::Remove(UAIGraphNode* Node)
{
	Node->Modify();
	if (UAIGraphNode* Above = Node->ParentNode)
	{
		Above->Modify();
		Above->RemoveSubNode(Node);
	}
	else
	{
		Node->BreakAllNodeLinks();
		Graph->RemoveNode(Node);
	}
	Order.RemoveSingle(Node);
	NewNodes.Remove(Node);
	Moved.Remove(Node);
	++Removed;
}

void FClaireonEQSScript::Finish()
{
	// The engine takes the order of the generators from their X
	for (int32 Index = 0; Index < Order.Num() && !Moved.IsEmpty(); ++Index)
	{
		UAIGraphNode* Node = Order[Index];
		const UAIGraphNode* Before = Index > 0 ? Order[Index - 1] : nullptr;
		if (Moved.Contains(Node))
		{
			const int32 Next = Order.IndexOfByPredicate([this](const UAIGraphNode* Each) { return !Moved.Contains(Each); });
			const UAIGraphNode* Near = Before ? Before : Order.IsValidIndex(Next) ? Order[Next] : nullptr;
			Node->NodePosX = Before ? Before->NodePosX + 340 : Near ? Near->NodePosX : Root->NodePosX;
			Node->NodePosY = Near ? Near->NodePosY : Root->NodePosY + 160;
		}
		else if (Before && Node->NodePosX < Before->NodePosX + 340)
		{
			Node->Modify();
			Node->NodePosX = Before->NodePosX + 340;
		}
	}
	// The options are built first, or the graph would bring the removed ones back
	Graph->UnlockUpdates();
	Graph->Initialize();
	Graph->NotifyGraphChanged();
}

FString FClaireonEQSScript::Report() const
{
	FString Out = FString::Printf(TEXT("%d node(s) added, %d value(s) set, %d node(s) removed"), NewNodes.Num(), ValuesSet, Removed);
	for (UAIGraphNode* Node : NewNodes)
	{
		const FString* Name = Names.FindKey(Node);
		Out += FString::Printf(TEXT("\n%s #%s"), Name ? **Name : *Settings(Node)->GetClass()->GetName(), *ShortId(Node));
	}
	return Out;
}
