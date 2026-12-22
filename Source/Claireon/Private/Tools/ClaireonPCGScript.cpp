// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonPCGScript.h"
#include "Tools/ClaireonPCGGraphHelpers.h"

#include "Elements/PCGExecuteBlueprint.h"
#include "Elements/PCGReroute.h"
#include "Elements/PCGUserParameterGet.h"
#include "Metadata/PCGDefaultValueInterface.h"
#include "PCGEdge.h"
#include "PCGGraph.h"
#include "PCGInputOutputSettings.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "PCGSubgraph.h"

FClaireonPCGScript::FClaireonPCGScript(UPCGGraph* InGraph, const UPCGGraph* Original)
	: Graph(InGraph)
	, Checked(Original ? Original : InGraph)
{
}

UPCGGraph* FClaireonPCGScript::MakeCopy(UPCGGraph* Graph)
{
	UPCGGraph* Copy = DuplicateObject<UPCGGraph>(Graph, GetTransientPackage());
	Copy->ClearFlags(RF_Public | RF_Standalone);
	return Copy;
}

TArray<UPCGNode*> FClaireonPCGScript::AllNodes() const
{
	TArray<UPCGNode*> Out = { Graph->GetInputNode() };
	Out.Append(Graph->GetNodes());
	Out.Add(Graph->GetOutputNode());
	Out.RemoveAll([](const UPCGNode* Node) { return !Node || !Node->GetSettings(); });
	return Out;
}

FString FClaireonPCGScript::Id(const UPCGNode* Node) const
{
	return Node == Graph->GetInputNode() ? TEXT("Input") : Node == Graph->GetOutputNode() ? TEXT("Output") : Node->GetName().Replace(TEXT(" "), TEXT("_"));
}

UPCGNode* FClaireonPCGScript::Find(const FString& Name) const
{
	for (UPCGNode* Node : AllNodes())
	{
		if (Id(Node).Equals(Name, ESearchCase::IgnoreCase))
		{
			return Node;
		}
	}
	return nullptr;
}

TArray<UPCGNode*> FClaireonPCGScript::SourcesOf(const UPCGNode* Node)
{
	TArray<UPCGNode*> Out;
	for (const UPCGPin* Pin : Node->GetInputPins())
	{
		for (const UPCGEdge* Edge : Pin->Edges)
		{
			if (Edge && Edge->InputPin && Edge->InputPin->Node)
			{
				Out.AddUnique(Edge->InputPin->Node);
			}
		}
	}
	const UPCGNamedRerouteUsageSettings* Usage = Cast<UPCGNamedRerouteUsageSettings>(Node->GetSettings());
	if (Usage && Usage->Declaration && Usage->Declaration->GetTypedOuter<UPCGNode>())
	{
		Out.AddUnique(Usage->Declaration->GetTypedOuter<UPCGNode>());
	}
	return Out;
}

FString FClaireonPCGScript::PinNames(const TArray<TObjectPtr<UPCGPin>>& Pins)
{
	return FString::JoinBy(Pins, TEXT(", "), [](const UPCGPin* Pin) { return Pin->Properties.Label.ToString(); });
}

FString FClaireonPCGScript::Write() const
{
	FString Out = FClaireonPropertyText::Write(Graph, FString(), { TEXT("UserParameters"), TEXT("GraphCustomization") });
	WriteParameters(*Graph->GetUserParametersStruct(), true, nullptr, Graph, FString(), Out);

	TArray<UPCGNode*> Order;
	const auto Visit = [&Order](auto& Self, UPCGNode* Node) -> void
	{
		if (Order.Contains(Node))
		{
			return;
		}
		// The place is taken first, a loop ends here
		Order.Add(Node);
		for (UPCGNode* Source : SourcesOf(Node))
		{
			Self(Self, Source);
		}
		Order.Remove(Node);
		Order.Add(Node);
	};
	for (UPCGNode* Node : AllNodes())
	{
		Visit(Visit, Node);
	}
	for (UPCGNode* Node : Order)
	{
		WriteNode(Node, Out);
	}

	for (const FPCGGraphCommentNodeData& Comment : Graph->GetCommentNodes())
	{
		const FIntRect Box(Comment.NodePosX, Comment.NodePosY, Comment.NodePosX + Comment.NodeWidth, Comment.NodePosY + Comment.NodeHeight);
		TArray<FString> Inside;
		for (const UPCGNode* Node : Order)
		{
			if (Box.Contains(FIntPoint(Node->PositionX, Node->PositionY)))
			{
				Inside.Add(TEXT("#") + Id(Node));
			}
		}
		Out += FString::Printf(TEXT("# comment '%s': %s\n"), *Comment.NodeComment.Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT(" ")), *FString::Join(Inside, TEXT(", ")));
	}
	return Out;
}

void FClaireonPCGScript::WriteParameters(const FInstancedPropertyBag& Bag, bool bTypes, const UPCGGraphInstance* Overrides, const UObject* Owner, const FString& Indent, FString& Out) const
{
	const UPropertyBag* Type = Bag.GetPropertyBagStruct();
	for (const FPropertyBagPropertyDesc& Desc : Type ? Type->GetPropertyDescs() : TConstArrayView<FPropertyBagPropertyDesc>())
	{
		if (Desc.CachedProperty && (!Overrides || Overrides->IsPropertyOverridden(Desc.CachedProperty)))
		{
			const FString Name = TEXT("Parameters.") + Desc.Name.ToString() + (bTypes ? TEXT(":") + FClaireonPropertyText::BagTypeText(Desc) : FString());
			FClaireonPropertyText::WriteValue(Desc.CachedProperty, Name, Desc.CachedProperty->ContainerPtrToValuePtr<void>(Bag.GetValue().GetMemory()), Owner, Indent, Out);
		}
	}
}

void FClaireonPCGScript::WriteNode(UPCGNode* Node, FString& Out) const
{
	const FString Indent = TEXT("  ");
	const UPCGSettings* Settings = Node->GetSettings();
	FString Body;
	if (Node->HasAuthoredTitle())
	{
		Body += FString::Printf(TEXT("%sNodeTitle = \"%s\"\n"), *Indent, *Node->GetAuthoredTitleName().ToString());
	}
	if (!Node->NodeComment.IsEmpty())
	{
		Body += FString::Printf(TEXT("%sNodeComment = \"%s\"\n"), *Indent, *Node->NodeComment.Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT("\\n")));
	}
	if (Node->IsInstance())
	{
		Body += FString::Printf(TEXT("%sSettings = %s\n"), *Indent, *Settings->GetPathName());
	}
	const UPCGBaseSubgraphSettings* Subgraph = Cast<UPCGBaseSubgraphSettings>(Settings);
	const UPCGGraphInstance* Instance = Subgraph ? Cast<UPCGGraphInstance>(Subgraph->GetSubgraphInterface()) : nullptr;
	if (Instance && Instance->Graph)
	{
		Body += FString::Printf(TEXT("%sSubgraph = %s\n"), *Indent, *Instance->Graph->GetPathName());
	}
	if (const UPCGUserParameterGetSettings* Get = Cast<UPCGUserParameterGetSettings>(Settings))
	{
		const FPropertyBagPropertyDesc* Desc = Graph->GetUserParametersStruct()->FindPropertyDescByID(Get->PropertyGuid);
		Body += FString::Printf(TEXT("%s%sParameter = %s\n"), *Indent, Desc ? TEXT("") : TEXT("# gone: "), Desc ? *Desc->Name.ToString() : *Get->PropertyName.ToString());
	}
	// A new object has values the class default does not have, the seed is one
	const UObject* Fresh = NewObject<UObject>(GetTransientPackage(), Node->GetSettingsInterface()->GetClass());
	Body += FClaireonPropertyText::Write(Node->GetSettingsInterface(), Indent, { TEXT("Settings"), TEXT("SubgraphInstance") }, Fresh);
	if (Instance)
	{
		WriteParameters(*Instance->GetUserParametersStruct(), false, Instance, Instance, Indent, Body);
	}
	const IPCGSettingsDefaultValueProvider* Defaults = Cast<IPCGSettingsDefaultValueProvider>(Settings);
	for (const UPCGPin* Pin : Defaults && Defaults->DefaultValuesAreEnabled() ? Node->GetInputPins() : TArray<TObjectPtr<UPCGPin>>())
	{
		const FName Label = Pin->Properties.Label;
		if (Pin->Edges.IsEmpty() && Defaults->IsPinDefaultValueEnabled(Label) && Defaults->IsPinDefaultValueActivated(Label))
		{
			const EPCGMetadataTypes Type = Defaults->GetPinDefaultValueType(Label);
			const bool bWords = Type == EPCGMetadataTypes::String || Type == EPCGMetadataTypes::Name || Type == EPCGMetadataTypes::SoftObjectPath || Type == EPCGMetadataTypes::SoftClassPath;
			const FString Value = Defaults->GetPinDefaultValueAsString(Label).Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT("\\n"));
			Body += FString::Printf(TEXT("%s%s:%s = %s\n"), *Indent, *Label.ToString(), *StaticEnum<EPCGMetadataTypes>()->GetNameStringByValue(static_cast<int64>(Type)), bWords ? *Value : *FClaireonPropertyText::ShortNumbers(Value));
		}
	}

	const UPCGNamedRerouteUsageSettings* Usage = Cast<UPCGNamedRerouteUsageSettings>(Settings);
	const UPCGNode* Declaration = Usage && Usage->Declaration ? Usage->Declaration->GetTypedOuter<UPCGNode>() : nullptr;
	if (Declaration)
	{
		Body += FString::Printf(TEXT("%sDeclaration <- #%s\n"), *Indent, *Id(Declaration));
	}
	for (const UPCGPin* Pin : Node->GetInputPins())
	{
		TArray<FString> Sources;
		for (const UPCGEdge* Edge : Pin->Edges)
		{
			if (Edge && Edge->InputPin && Edge->InputPin->Node)
			{
				Sources.Add(FString::Printf(TEXT("#%s.%s"), *Id(Edge->InputPin->Node), *Edge->InputPin->Properties.Label.ToString()));
			}
		}
		// The usage is linked to its declaration above
		if (!Sources.IsEmpty() && !Declaration)
		{
			Body += FString::Printf(TEXT("%s%s <- %s\n"), *Indent, *Pin->Properties.Label.ToString(), *FString::Join(Sources, TEXT(", ")));
		}
	}

	const bool bFixed = Node == Graph->GetInputNode() || Node == Graph->GetOutputNode();
	if (!bFixed || !Body.IsEmpty())
	{
		Out += (bFixed ? Id(Node) : ClaireonPCGGraphHelpers::GetSettingsShortName(Settings) + TEXT(" #") + Id(Node)) + TEXT("\n") + Body;
	}
}

bool FClaireonPCGScript::Run(const FString& Script, FString& OutError)
{
	// The graph tells its users once, when all is done
	const ClaireonPCGGraphHelpers::FPCGGraphNotifyPauseScope Pause(Graph);
	UPCGNode* const Root = nullptr;
	const bool bOk = FClaireonTreeText::Run<UPCGNode*>(Script,
		[this](const FClaireonTreeText::FNodeLine& Line, UPCGNode* const* Above, UPCGNode*& OutNode, FString& Error)
		{
			if (Above)
			{
				Error = TEXT("nodes are not nested, connect them with 'Pin <- #id.Pin'");
				return false;
			}
			return RunNode(Line, OutNode, Error);
		},
		[this](UPCGNode* const& Node, const FString& Line, FString& Error)
		{
			return RunValue(Node, Line, Error);
		},
		[this](const FString& Name, FString& Error)
		{
			return Remove(Name, Error);
		},
		OutError, &Root);
	for (int32 Index = 0; bOk && Index < Links.Num(); ++Index)
	{
		FString Error;
		if (!RunLink(Links[Index], Error))
		{
			OutError = FString::Printf(TEXT("script line '%s <- %s': %s"), *Links[Index].Pin, *Links[Index].Sources, *Error);
			return false;
		}
	}
	return bOk;
}

bool FClaireonPCGScript::RunNode(const FClaireonTreeText::FNodeLine& Line, UPCGNode*& OutNode, FString& OutError)
{
	const FString Name = !Line.Id.IsEmpty() ? Line.Id : Line.Name;
	const bool bFixed = Line.Class == TEXT("Input") || Line.Class == TEXT("Output");
	if (bFixed && Name.IsEmpty())
	{
		OutNode = Line.Class == TEXT("Input") ? Graph->GetInputNode() : Graph->GetOutputNode();
		return true;
	}
	UClass* Class = Line.Class.IsEmpty() ? nullptr : ClaireonPCGGraphHelpers::ResolveSettingsClass(Line.Class, OutError);
	if (!Class && !Line.Class.IsEmpty())
	{
		OutError = FString::Printf(TEXT("node class '%s' not found, pcg_list_node_types shows them"), *Line.Class);
		return false;
	}
	OutNode = Name.IsEmpty() ? nullptr : Find(Name);
	if (OutNode)
	{
		if (!Line.Name.IsEmpty())
		{
			OutError = FString::Printf(TEXT("there is a node '%s' already, write '#%s' to edit it"), *Name, *Name);
			return false;
		}
		if (Class && OutNode->GetSettings()->GetClass() != Class)
		{
			OutError = FString::Printf(TEXT("node '%s' is a %s, not a %s"), *Name, *ClaireonPCGGraphHelpers::GetSettingsShortName(OutNode->GetSettings()), *Line.Class);
			return false;
		}
		return true;
	}
	if (!Class)
	{
		OutError = FString::Printf(TEXT("node reference '#%s' not found, pcg_get_text shows the names"), *Name);
		return false;
	}
	if (Class->HasAnyClassFlags(CLASS_Abstract) || Class->IsChildOf<UPCGGraphInputOutputSettings>())
	{
		OutError = FString::Printf(TEXT("a node of the class '%s' cannot be made"), *Line.Class);
		return false;
	}

	UPCGSettings* Settings = nullptr;
	OutNode = Graph->AddNodeOfType(Class, Settings);
	if (!OutNode)
	{
		OutError = FString::Printf(TEXT("a node of the class '%s' was not made"), *Line.Class);
		return false;
	}
	NewNodes.Add(OutNode);
	if (!Name.IsEmpty() && OutNode->GetName() != Name)
	{
		// A node that was removed earlier can still have the name
		if (UObject* Old = StaticFindObjectFast(nullptr, Graph, FName(*Name)))
		{
			if (!Old->IsA<UPCGNode>())
			{
				OutError = FString::Printf(TEXT("the name '%s' is taken"), *Name);
				return false;
			}
			Old->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
		}
		OutNode->Rename(*Name, nullptr, REN_DontCreateRedirectors);
	}
	return true;
}

bool FClaireonPCGScript::RunValue(UPCGNode* Node, const FString& Line, FString& OutError)
{
	FLink Link;
	if (FClaireonTreeText::IsLink(Line) && Line.Split(TEXT("<-"), &Link.Pin, &Link.Sources))
	{
		Link.Target = Node;
		Link.Pin.TrimStartAndEndInline();
		Link.Sources.TrimStartAndEndInline();
		Links.Add(Link);
		OutError = TEXT("the graph itself has no pins, write the link under 'Output'");
		return Node != nullptr;
	}
	++ValuesSet;
	const bool bParameter = Line.StartsWith(TEXT("Parameters.")) || Line.StartsWith(TEXT("del Parameters."));
	if (!Node)
	{
		Graph->Modify();
		return bParameter ? RunParameter(Line, OutError) : FClaireonPropertyText::Apply(Graph, Line, OutError);
	}

	FString Name;
	FString Value;
	Line.Split(TEXT("="), &Name, &Value);
	Name.TrimStartAndEndInline();
	Value.TrimStartAndEndInline();
	UPCGSettings* Settings = Node->GetSettings();
	if (Name == TEXT("NodeTitle") || Name == TEXT("NodeComment"))
	{
		const FString Words = Value.TrimQuotes();
		Node->Modify();
		if (Name == TEXT("NodeTitle"))
		{
			Node->SetNodeTitle(Words.IsEmpty() ? NAME_None : FName(*Words));
			return true;
		}
		Node->NodeComment = Words.Replace(TEXT("\\n"), TEXT("\n"));
		Node->bCommentBubbleVisible = !Words.IsEmpty();
		return true;
	}
	if (Name == TEXT("Settings"))
	{
		return SetSettingsAsset(Node, Value, OutError);
	}
	if (Node->IsInstance() && Name != TEXT("bEnabled"))
	{
		OutError = FString::Printf(TEXT("the values of '#%s' are in %s, change them there or write 'Settings = None' first"), *Id(Node), *Settings->GetPathName());
		return false;
	}
	UPCGBaseSubgraphSettings* Subgraph = Cast<UPCGBaseSubgraphSettings>(Settings);
	if (Subgraph && bParameter)
	{
		return RunOverride(Node, Line, OutError);
	}
	if (Subgraph && Name == TEXT("Subgraph"))
	{
		UPCGGraphInterface* Target = Value == TEXT("None") ? nullptr : LoadObject<UPCGGraphInterface>(nullptr, *Value, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Target && Value != TEXT("None"))
		{
			OutError = FString::Printf(TEXT("'%s' is no PCG graph"), *Value);
			return false;
		}
		const UPCGGraph* Inner = Target ? Target->GetGraph() : nullptr;
		if (Inner && (Inner == Checked || Inner->Contains(Checked)))
		{
			OutError = FString::Printf(TEXT("'%s' cannot run here, it is this graph or runs it itself"), *Value);
			return false;
		}
		Subgraph->Modify();
		if (UPCGGraphInterface* Instance = Subgraph->GetSubgraphInterface())
		{
			Instance->Modify();
		}
		Subgraph->SetSubgraph(Target);
		OutError = FString::Printf(TEXT("'%s' was not set"), *Value);
		return Subgraph->GetSubgraph() == Inner;
	}
	if (Settings->IsA<UPCGUserParameterGetSettings>() && Name == TEXT("Parameter"))
	{
		return ClaireonPCGGraphHelpers::SetNodeProperty(Node, TEXT("PropertyGuid"), Value, OutError);
	}
	bool bPin = false;
	const bool bPinSet = RunPinValue(Node, Line, bPin, OutError);
	if (bPin)
	{
		return bPinSet;
	}
	Node->GetSettingsInterface()->Modify();
	if (!FClaireonPropertyText::Apply(Node->GetSettingsInterface(), Line, OutError))
	{
		return false;
	}
	// Blueprint nodes and others with own pins get them from the values
	TSet<UPCGNode*> Touched;
	Node->PropagateDynamicPinTypes(Touched);
	return true;
}

bool FClaireonPCGScript::SetSettingsAsset(UPCGNode* Node, const FString& Path, FString& OutError)
{
	UPCGSettings* Old = Node->GetSettings();
	Node->Modify();
	if (Path == TEXT("None"))
	{
		if (Node->IsInstance())
		{
			UPCGSettings* Own = DuplicateObject<UPCGSettings>(Old, Node);
			Own->ClearFlags(RF_Public | RF_Standalone);
			Own->SetFlags(RF_Transactional);
			Node->SetSettingsInterface(Own);
		}
		return true;
	}
	UPCGSettings* Asset = LoadObject<UPCGSettings>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Asset || Asset->GetClass() != Old->GetClass())
	{
		OutError = FString::Printf(TEXT("'%s' is no settings asset of the class %s"), *Path, *ClaireonPCGGraphHelpers::GetSettingsShortName(Old));
		return false;
	}
	if (Node->IsInstance() && Asset == Old)
	{
		return true;
	}
	UPCGSettingsInstance* Instance = NewObject<UPCGSettingsInstance>(Node, NAME_None, RF_Transactional);
	Instance->SetSettings(Asset);
	Node->SetSettingsInterface(Instance);
	return true;
}

bool FClaireonPCGScript::RunParameter(const FString& Line, FString& OutError)
{
	const bool bDelete = Line.StartsWith(TEXT("del "));
	FString Body = Line.Mid(bDelete ? 4 : 0).TrimStart();
	Body.RemoveFromStart(TEXT("Parameters."));
	const FInstancedPropertyBag* Bag = Graph->GetUserParametersStruct();
	if (bDelete)
	{
		const FName Name(*Body.TrimEnd());
		for (const UPCGNode* Node : Graph->GetNodes())
		{
			const UPCGUserParameterGetSettings* Get = Node ? Cast<UPCGUserParameterGetSettings>(Node->GetSettings()) : nullptr;
			if (Get && Get->PropertyName == Name)
			{
				OutError = FString::Printf(TEXT("parameter '%s' is used by '#%s', remove the node first"), *Name.ToString(), *Id(Node));
				return false;
			}
		}
		bool bGone = false;
		Graph->UpdateUserParametersStruct([&](FInstancedPropertyBag& Parameters) { bGone = Parameters.RemovePropertyByName(Name) == EPropertyBagAlterationResult::Success; });
		OutError = FString::Printf(TEXT("parameter '%s' not found"), *Name.ToString());
		return bGone;
	}

	FString Name;
	FString Value;
	FString Type;
	Body.Split(TEXT("="), &Name, &Value);
	Name.Split(TEXT(":"), &Name, &Type);
	Name.TrimStartAndEndInline();
	const FPropertyBagPropertyDesc* Old = Bag->FindPropertyDescByName(FName(*Name));
	if (!Type.IsEmpty())
	{
		FPropertyBagPropertyDesc Desc;
		if (!FClaireonPropertyText::ParseBagType(Type, FName(*Name), Desc, OutError))
		{
			return false;
		}
		if (Old && FClaireonPropertyText::BagTypeText(*Old) != FClaireonPropertyText::BagTypeText(Desc))
		{
			OutError = FString::Printf(TEXT("parameter '%s' is %s. To change the type, remove it first: 'del Parameters.%s'"), *Name, *FClaireonPropertyText::BagTypeText(*Old), *Name);
			return false;
		}
		if (!Old && Graph->AddUserParameters({ Desc }) != EPropertyBagAlterationResult::Success)
		{
			OutError = FString::Printf(TEXT("parameter '%s' was not added"), *Name);
			return false;
		}
		Old = Bag->FindPropertyDescByName(FName(*Name));
	}
	if (!Old)
	{
		OutError = FString::Printf(TEXT("parameter '%s' not found, a new one needs a type, like 'Parameters.Density:double = 0.5'"), *Name);
		return false;
	}
	return FClaireonPropertyText::Apply(Graph, TEXT("UserParameters.") + Name + TEXT(" =") + Value, OutError);
}

bool FClaireonPCGScript::RunOverride(UPCGNode* Node, const FString& Line, FString& OutError)
{
	UPCGGraphInstance* Instance = Cast<UPCGGraphInstance>(CastChecked<UPCGBaseSubgraphSettings>(Node->GetSettings())->GetSubgraphInterface());
	const bool bDelete = Line.StartsWith(TEXT("del "));
	FString Name = Line.Mid(bDelete ? 4 : 0).TrimStart();
	FString Value;
	Name.Split(TEXT("="), &Name, &Value);
	Name.TrimStartAndEndInline();
	Name.RemoveFromStart(TEXT("Parameters."));
	const FInstancedPropertyBag* Bag = Instance && Instance->GetGraph() ? Instance->GetUserParametersStruct() : nullptr;
	const FPropertyBagPropertyDesc* Desc = Bag ? Bag->FindPropertyDescByName(FName(*Name)) : nullptr;
	if (!Desc || !Desc->CachedProperty)
	{
		OutError = Bag ? FString::Printf(TEXT("'%s' is no parameter of %s"), *Name, *Instance->GetGraph()->GetPathName()) : FString(TEXT("set 'Subgraph = /Game/Path' first"));
		return false;
	}
	Instance->Modify();
	Instance->UpdatePropertyOverride(Desc->CachedProperty, !bDelete);
	return bDelete || FClaireonPropertyText::Apply(Instance, TEXT("ParametersOverrides.Parameters.") + Name + TEXT(" =") + Value, OutError);
}

bool FClaireonPCGScript::RunPinValue(UPCGNode* Node, const FString& Line, bool& bOutFound, FString& OutError)
{
	IPCGSettingsDefaultValueProvider* Defaults = Cast<IPCGSettingsDefaultValueProvider>(Node->GetSettings());
	const bool bDelete = Line.StartsWith(TEXT("del "));
	FString Name = Line.Mid(bDelete ? 4 : 0).TrimStart();
	FString Value;
	FString TypeName;
	Name.Split(TEXT("="), &Name, &Value);
	Name.Split(TEXT(":"), &Name, &TypeName);
	Name.TrimStartAndEndInline();
	Value.TrimStartAndEndInline();
	const FName Label(*Name);
	bOutFound = Defaults && Node->GetInputPin(Label) && Defaults->DefaultValuesAreEnabled() && Defaults->IsPinDefaultValueEnabled(Label);
	if (!bOutFound)
	{
		return false;
	}
	Node->GetSettings()->Modify();
	Defaults->SetPinDefaultValueIsActivated(Label, !bDelete);
	if (bDelete)
	{
		return true;
	}
	const UEnum* Types = StaticEnum<EPCGMetadataTypes>();
	const int64 Type = TypeName.IsEmpty() ? static_cast<int64>(Defaults->GetPinDefaultValueType(Label)) : Types->GetValueByNameString(TypeName.TrimStartAndEnd());
	if (Type == INDEX_NONE || !Defaults->IsPinDefaultValueMetadataTypeValid(Label, static_cast<EPCGMetadataTypes>(Type)))
	{
		TArray<FString> Valid;
		for (int64 Each = 0; Each < static_cast<int64>(EPCGMetadataTypes::Count); ++Each)
		{
			if (Defaults->IsPinDefaultValueMetadataTypeValid(Label, static_cast<EPCGMetadataTypes>(Each)))
			{
				Valid.Add(Types->GetNameStringByValue(Each));
			}
		}
		OutError = FString::Printf(TEXT("pin '%s' does not take '%s'. Types: %s"), *Name, *TypeName.TrimStartAndEnd(), *FString::Join(Valid, TEXT(", ")));
		return false;
	}
	// The value has to exist before its type can change
	Defaults->SetPinDefaultValue(Label, Defaults->GetPinDefaultValueAsString(Label), true);
	if (static_cast<int64>(Defaults->GetPinDefaultValueType(Label)) != Type)
	{
		Defaults->ConvertPinDefaultValueMetadataType(Label, static_cast<EPCGMetadataTypes>(Type));
	}
	Defaults->SetPinDefaultValue(Label, Value.Replace(TEXT("\\n"), TEXT("\n")), true);
	return true;
}

bool FClaireonPCGScript::RunLink(const FLink& Link, FString& OutError)
{
	// The script can remove a node after a line of it
	if (!AllNodes().Contains(Link.Target))
	{
		return true;
	}
	TArray<UPCGPin*> Sources;
	TArray<FString> Names;
	Link.Sources.ParseIntoArray(Names, TEXT(","));
	UPCGNamedRerouteUsageSettings* Usage = Cast<UPCGNamedRerouteUsageSettings>(Link.Target->GetSettings());
	const bool bDeclaration = Usage && Link.Pin == TEXT("Declaration");
	for (const FString& Text : Link.Sources == TEXT("None") ? TArray<FString>() : Names)
	{
		FString Name = Text.TrimStartAndEnd();
		FString Label;
		Name.Split(TEXT("."), &Name, &Label);
		Name.RemoveFromStart(TEXT("#"));
		UPCGNode* Node = Find(Name);
		if (!Node)
		{
			OutError = FString::Printf(TEXT("node reference '#%s' not found, pcg_get_text shows the names"), *Name);
			return false;
		}
		const TArray<TObjectPtr<UPCGPin>>& Pins = Node->GetOutputPins();
		UPCGPin* Pin = !Label.IsEmpty() ? Node->GetOutputPin(FName(*Label)) : !Pins.IsEmpty() ? Pins[0].Get() : nullptr;
		if (!Pin)
		{
			OutError = FString::Printf(TEXT("pin '%s' not found on '#%s'. Outputs: %s"), *Label, *Name, *PinNames(Pins));
			return false;
		}
		Sources.AddUnique(Pin);
	}
	++LinksMade;
	if (bDeclaration)
	{
		UPCGNamedRerouteDeclarationSettings* Declaration = Sources.IsEmpty() ? nullptr : Cast<UPCGNamedRerouteDeclarationSettings>(Sources[0]->Node->GetSettings());
		if (!Declaration)
		{
			OutError = TEXT("a usage is linked to one NamedRerouteDeclaration");
			return false;
		}
		Usage->Modify();
		Usage->Declaration = Declaration;
		// The hidden output of the declaration carries the data
		Sources = { Sources[0]->Node->GetOutputPins().Last() };
	}

	UPCGPin* Target = bDeclaration && !Link.Target->GetInputPins().IsEmpty() ? Link.Target->GetInputPins()[0].Get() : Link.Target->GetInputPin(FName(*Link.Pin));
	if (!Target)
	{
		OutError = FString::Printf(TEXT("pin '%s' not found on '#%s'. Inputs: %s"), *Link.Pin, *Id(Link.Target), *PinNames(Link.Target->GetInputPins()));
		return false;
	}
	TArray<UPCGPin*> Current;
	for (const UPCGEdge* Edge : Target->Edges)
	{
		Current.Add(Edge ? Edge->InputPin.Get() : nullptr);
	}
	if (Current == Sources)
	{
		return true;
	}
	if (Sources.Num() > 1 && !Target->AllowsMultipleConnections())
	{
		OutError = FString::Printf(TEXT("pin '%s' takes one link"), *Link.Pin);
		return false;
	}
	for (UPCGPin* Source : Sources)
	{
		FText Reason;
		Source->GetCompatibilityWithOtherPin(Target, &Reason);
		if (!Source->IsCompatible(Target))
		{
			OutError = FString::Printf(TEXT("cannot connect '#%s.%s' to '%s'. %s"), *Id(Source->Node), *Source->Properties.Label.ToString(), *Link.Pin, *Reason.ToString());
			return false;
		}
		TArray<UPCGNode*> Behind = { Source->Node };
		for (int32 Index = 0; Index < Behind.Num(); ++Index)
		{
			if (Behind[Index] == Link.Target)
			{
				OutError = FString::Printf(TEXT("cannot connect: '#%s' already feeds '#%s', that makes a loop"), *Id(Link.Target), *Id(Source->Node));
				return false;
			}
			for (UPCGNode* Next : SourcesOf(Behind[Index]))
			{
				Behind.AddUnique(Next);
			}
		}
	}
	// All links are made again, their order is the order of the data
	Graph->Modify();
	Graph->RemoveInboundEdges(Link.Target, Target->Properties.Label);
	for (UPCGPin* Source : Sources)
	{
		Graph->AddLabeledEdge(Source->Node, Source->Properties.Label, Link.Target, Target->Properties.Label);
	}
	return true;
}

bool FClaireonPCGScript::Remove(const FString& Name, FString& OutError)
{
	UPCGNode* Node = Find(Name);
	if (!Node || Node == Graph->GetInputNode() || Node == Graph->GetOutputNode())
	{
		OutError = Node ? FString::Printf(TEXT("'%s' belongs to the graph and stays"), *Name) : FString::Printf(TEXT("node reference '#%s' not found, pcg_get_text shows the names"), *Name);
		return false;
	}
	for (UPCGNode* Other : Graph->GetNodes())
	{
		UPCGNamedRerouteUsageSettings* Usage = Other ? Cast<UPCGNamedRerouteUsageSettings>(Other->GetSettings()) : nullptr;
		if (Usage && Usage->Declaration == Node->GetSettings())
		{
			Usage->Modify();
			Usage->Declaration = nullptr;
		}
	}
	Graph->RemoveNode(Node);
	NewNodes.Remove(Node);
	++Removed;
	return true;
}

FIntPoint FClaireonPCGScript::Size(const UPCGNode* Node)
{
	const auto Shown = [](const TArray<TObjectPtr<UPCGPin>>& Pins)
	{
		int32 Count = 0;
		for (const UPCGPin* Pin : Pins)
		{
			Count += Pin->Properties.IsAdvancedPin() && Pin->Edges.IsEmpty() ? 0 : 1;
		}
		return Count;
	};
	return FIntPoint(240, 60 + 26 * FMath::Max(Shown(Node->GetInputPins()), Shown(Node->GetOutputPins())));
}

void FClaireonPCGScript::PlaceNew()
{
	const TArray<UPCGNode*> All = AllNodes();
	TMap<UPCGNode*, TArray<UPCGNode*>> Users;
	for (UPCGNode* Node : All)
	{
		for (UPCGNode* Source : SourcesOf(Node))
		{
			Users.FindOrAdd(Source).Add(Node);
		}
	}
	TArray<UPCGNode*> Order;
	TSet<UPCGNode*> Seen;
	const auto Visit = [&](auto& Self, UPCGNode* Node) -> void
	{
		bool bSeen = false;
		Seen.Add(Node, &bSeen);
		for (UPCGNode* Source : bSeen ? TArray<UPCGNode*>() : SourcesOf(Node))
		{
			Self(Self, Source);
		}
		if (!bSeen && NewNodes.Contains(Node))
		{
			Order.Add(Node);
		}
	};
	for (UPCGNode* Node : NewNodes)
	{
		Visit(Visit, Node);
	}

	TArray<UPCGNode*> Placed = All;
	Placed.RemoveAll([this](UPCGNode* Node) { return NewNodes.Contains(Node); });
	for (UPCGNode* Node : Order)
	{
		TOptional<FIntPoint> At;
		for (const UPCGNode* Source : SourcesOf(Node))
		{
			const FIntPoint Right(Source->PositionX + Size(Source).X + 80, Source->PositionY);
			At = At ? FIntPoint(FMath::Max(At->X, Right.X), At->Y) : Right;
		}
		for (const UPCGNode* User : At ? TArray<UPCGNode*>() : Users.FindRef(Node))
		{
			if (Placed.Contains(User))
			{
				At = FIntPoint(User->PositionX - Size(Node).X - 80, User->PositionY);
			}
		}
		Node->PositionX = At ? At->X : 0;
		Node->PositionY = At ? At->Y : 0;

		// What it feeds makes room to the right
		TArray<UPCGNode*> Behind;
		int32 Shift = 0;
		for (UPCGNode* User : Users.FindRef(Node))
		{
			if (Placed.Contains(User))
			{
				Behind.AddUnique(User);
				Shift = FMath::Max(Shift, Node->PositionX + Size(Node).X + 80 - User->PositionX);
			}
		}
		for (int32 Index = 0; Shift > 0 && Index < Behind.Num(); ++Index)
		{
			Behind[Index]->Modify();
			Behind[Index]->PositionX += Shift;
			for (UPCGNode* User : Users.FindRef(Behind[Index]))
			{
				if (Placed.Contains(User))
				{
					Behind.AddUnique(User);
				}
			}
		}

		// Down until nothing is under it
		for (bool bMoved = true; bMoved;)
		{
			bMoved = false;
			for (const UPCGNode* Other : Placed)
			{
				const FIntPoint Mine = Size(Node);
				const FIntPoint Taken = Size(Other);
				if (Node->PositionX < Other->PositionX + Taken.X + 20 && Other->PositionX < Node->PositionX + Mine.X + 20 && Node->PositionY < Other->PositionY + Taken.Y + 20 && Other->PositionY < Node->PositionY + Mine.Y + 20)
				{
					Node->PositionY = Other->PositionY + Taken.Y + 20;
					bMoved = true;
				}
			}
		}
		Placed.Add(Node);
	}
}

FString FClaireonPCGScript::Report() const
{
	FString Out = FString::Printf(TEXT("%d node(s) added, %d value(s) set, %d link(s), %d removed"), NewNodes.Num(), ValuesSet, LinksMade, Removed);
	if (!NewNodes.IsEmpty())
	{
		Out += TEXT("\nnew: ") + FString::JoinBy(NewNodes, TEXT(", "), [this](const UPCGNode* Node) { return Id(Node); });
	}
	return Out;
}
