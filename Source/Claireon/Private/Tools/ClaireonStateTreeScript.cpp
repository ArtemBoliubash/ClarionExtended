// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonStateTreeScript.h"
#include "Tools/ClaireonPropertyText.h"
#include "Tools/ClaireonStateTreeHelpers.h"
#include "ClaireonNameResolver.h"

#include "Blueprint/StateTreeConditionBlueprintBase.h"
#include "Blueprint/StateTreeConsiderationBlueprintBase.h"
#include "Blueprint/StateTreeEvaluatorBlueprintBase.h"
#include "Blueprint/StateTreeTaskBlueprintBase.h"
#include "Editor.h"
#include "PropertyBindingPath.h"
#include "PropertyBindingTypes.h"
#include "StateTree.h"
#include "StateTreeConditionBase.h"
#include "StateTreeConsiderationBase.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditorNode.h"
#include "StateTreeEvaluatorBase.h"
#include "StateTreeSchema.h"
#include "StateTreeState.h"
#include "StateTreeTaskBase.h"
#include "StateTreeViewModel.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/StructOnScope.h"

FClaireonStateTreeScript::FClaireonStateTreeScript(UStateTree* InTree)
	: Tree(InTree)
	, Data(Cast<UStateTreeEditorData>(InTree->EditorData))
{
}

UStateTree* FClaireonStateTreeScript::MakeCopy(const UStateTree* Original)
{
	// Duplicating the whole asset would give new ids and compile the copy
	const UStateTreeEditorData* From = CastChecked<UStateTreeEditorData>(Original->EditorData);
	UStateTree* Copy = NewObject<UStateTree>(GetTransientPackage(), Original->GetClass());
	UStateTreeEditorData* To = NewObject<UStateTreeEditorData>(Copy, From->GetClass());
	Copy->EditorData = To;
	const auto CopyInner = [To](const FObjectProperty* Property, void* Value)
	{
		if (const UObject* Inner = Property->GetObjectPropertyValue(Value))
		{
			Property->SetObjectPropertyValue(Value, DuplicateObject<UObject>(Inner, To));
		}
	};
	for (TFieldIterator<FProperty> It(From->GetClass()); It; ++It)
	{
		void* Value = It->ContainerPtrToValuePtr<void>(To);
		It->CopyCompleteValue(Value, It->ContainerPtrToValuePtr<void>(From));
		const FObjectProperty* Object = CastField<FObjectProperty>(*It);
		const FArrayProperty* Array = CastField<FArrayProperty>(*It);
		const FObjectProperty* Element = Array ? CastField<FObjectProperty>(Array->Inner) : nullptr;
		if (Object && Object->HasAnyPropertyFlags(CPF_InstancedReference))
		{
			CopyInner(Object, Value);
		}
		else if (Element && Element->HasAnyPropertyFlags(CPF_InstancedReference))
		{
			FScriptArrayHelper Helper(Array, Value);
			for (int32 Index = 0; Index < Helper.Num(); ++Index)
			{
				CopyInner(Element, Helper.GetRawPtr(Index));
			}
		}
	}
	for (TArray<FStateTreeEditorNode>* Row : { &To->Evaluators, &To->GlobalTasks })
	{
		for (FStateTreeEditorNode& Node : *Row)
		{
			Node.InstanceObject = Node.InstanceObject ? DuplicateObject<UObject>(Node.InstanceObject, To) : nullptr;
			Node.ExecutionRuntimeDataObject = Node.ExecutionRuntimeDataObject ? DuplicateObject<UObject>(Node.ExecutionRuntimeDataObject, To) : nullptr;
		}
	}
	To->EditorBindings.SetBindingsOwner(To);
	return Copy;
}

void FClaireonStateTreeScript::Walk(TFunctionRef<void(const FPlace&)> Visit) const
{
	const auto VisitRow = [&Visit](TArray<FStateTreeEditorNode>& Row, const FString& Path, UStateTreeState* State, FStateTreeTransition* Transition)
	{
		for (int32 Index = 0; Index < Row.Num(); ++Index)
		{
			FPlace Place;
			Place.Id = Row[Index].ID;
			Place.State = State;
			Place.Transition = Transition;
			Place.Node = &Row[Index];
			Place.Row = &Row;
			Place.Index = Index;
			Place.Path = FString::Printf(TEXT("%s[%d]"), *Path, Index);
			Visit(Place);
		}
	};
	const auto VisitState = [&](auto& Self, UStateTreeState* State) -> void
	{
		if (!State)
		{
			return;
		}
		FPlace Place;
		Place.Id = State->ID;
		Place.State = State;
		Visit(Place);
		VisitRow(State->EnterConditions, TEXT("EnterConditions"), State, nullptr);
		VisitRow(State->Tasks, TEXT("Tasks"), State, nullptr);
		if (State->SingleTask.Node.IsValid())
		{
			FPlace Single;
			Single.Id = State->SingleTask.ID;
			Single.State = State;
			Single.Node = &State->SingleTask;
			Single.Path = TEXT("SingleTask");
			Visit(Single);
		}
		VisitRow(State->Considerations, TEXT("Considerations"), State, nullptr);
		for (int32 Index = 0; Index < State->Transitions.Num(); ++Index)
		{
			FPlace Link;
			Link.Id = State->Transitions[Index].ID;
			Link.State = State;
			Link.Transition = &State->Transitions[Index];
			Link.Index = Index;
			Link.Path = FString::Printf(TEXT("Transitions[%d]"), Index);
			Visit(Link);
			VisitRow(State->Transitions[Index].Conditions, Link.Path + TEXT(".Conditions"), State, Link.Transition);
		}
		for (UStateTreeState* Child : State->Children)
		{
			Self(Self, Child);
		}
	};
	VisitRow(Data->Evaluators, TEXT("Evaluators"), nullptr, nullptr);
	VisitRow(Data->GlobalTasks, TEXT("GlobalTasks"), nullptr, nullptr);
	for (UStateTreeState* State : Data->SubTrees)
	{
		VisitState(VisitState, State);
	}
}

bool FClaireonStateTreeScript::Find(const FGuid& Id, FPlace& Out) const
{
	bool bFound = false;
	Walk([&](const FPlace& Place)
	{
		if (!bFound && Place.Id == Id)
		{
			Out = Place;
			bFound = true;
		}
	});
	return bFound;
}

FString FClaireonStateTreeScript::ShortId(const FGuid& Id) const
{
	const FString Full = Id.ToString(EGuidFormats::DigitsLower);
	int32 Length = 4;
	Walk([&](const FPlace& Place)
	{
		while (Place.Id != Id && Length < 32 && Place.Id.ToString(EGuidFormats::DigitsLower).StartsWith(Full.Left(Length)))
		{
			++Length;
		}
	});
	return Full.Left(Length);
}

bool FClaireonStateTreeScript::FindId(const FString& Text, FGuid& OutId, FString& OutError) const
{
	if (const FGuid* Named = Names.Find(Text))
	{
		OutId = *Named;
		return true;
	}
	TArray<FGuid> ById;
	TArray<FGuid> ByName;
	const FString Digits = Text.Replace(TEXT("-"), TEXT("")).ToLower();
	Walk([&](const FPlace& Place)
	{
		if (Digits.Len() >= 4 && Place.Id.ToString(EGuidFormats::DigitsLower).StartsWith(Digits))
		{
			ById.Add(Place.Id);
		}
		if (Place.IsState() && Place.State->Name.ToString().Equals(Text, ESearchCase::IgnoreCase))
		{
			ByName.Add(Place.Id);
		}
	});
	const TArray<FGuid>& Found = ById.Num() > 0 ? ById : ByName;
	if (Found.Num() != 1)
	{
		OutError = Found.Num() > 1
			? FString::Printf(TEXT("ambiguous node reference '#%s', write more characters of the id"), *Text)
			: FString::Printf(TEXT("node reference '#%s' not found, statetree_get_text shows the ids"), *Text);
		return false;
	}
	OutId = Found[0];
	return true;
}

UObject* FClaireonStateTreeScript::OwnerOf(const FPlace& Place) const
{
	return Place.State ? static_cast<UObject*>(Place.State) : Data;
}

FInstancedPropertyBag* FClaireonStateTreeScript::RootParameters() const
{
	const FStructProperty* Property = FindFProperty<FStructProperty>(Data->GetClass(), TEXT("RootParameterPropertyBag"));
	return Property ? Property->ContainerPtrToValuePtr<FInstancedPropertyBag>(Data) : nullptr;
}

FString FClaireonStateTreeScript::Head(const FString& Line)
{
	int32 End = 0;
	while (End < Line.Len() && !FCString::Strchr(TEXT(".[=+"), Line[End]))
	{
		++End;
	}
	return Line.Left(End).TrimEnd();
}

FString FClaireonStateTreeScript::Write() const
{
	FString Out = FClaireonPropertyText::Write(Data, FString(), { TEXT("Evaluators"), TEXT("GlobalTasks"), TEXT("RootParameterPropertyBag"), TEXT("RootParameters"), TEXT("Colors"), TEXT("Extensions") });
	if (const FInstancedPropertyBag* Bag = RootParameters())
	{
		WriteParameters(*Bag, Data, FString(), Out);
	}
	Walk([&](const FPlace& Place)
	{
		if (!Place.State)
		{
			WriteNode(Place, FString(), Out);
		}
	});
	for (UStateTreeState* State : Data->SubTrees)
	{
		if (State)
		{
			WriteState(State, FString(), Out);
		}
	}
	return Out;
}

void FClaireonStateTreeScript::WriteState(UStateTreeState* State, const FString& Indent, FString& Out) const
{
	const FString Deeper = Indent + TEXT("  ");
	const FString Name = State->Name.ToString();
	const bool bPlain = !Name.IsEmpty() && !Name.Contains(TEXT(" ")) && !Name.Contains(TEXT("#")) && !Name.Contains(TEXT("="));
	Out += FString::Printf(TEXT("%sState%s #%s\n"), *Indent, bPlain ? *(TEXT(" as ") + Name) : TEXT(""), *ShortId(State->ID));
	if (!bPlain)
	{
		Out += FString::Printf(TEXT("%sName = \"%s\"\n"), *Deeper, *Name);
	}
	Out += FClaireonPropertyText::Write(State, Deeper, { TEXT("Name"), TEXT("ID"), TEXT("ColorRef"), TEXT("LinkedSubtree"), TEXT("Parameters"), TEXT("EnterConditions"), TEXT("Tasks"), TEXT("SingleTask"), TEXT("Considerations"), TEXT("Transitions") });
	if (State->Type == EStateTreeStateType::Linked)
	{
		Out += FString::Printf(TEXT("%sLinkedSubtree = %s\n"), *Deeper, *LinkText(State->LinkedSubtree));
	}
	WriteParameters(State->Parameters.Parameters, State, Deeper, Out);

	Walk([&](const FPlace& Place)
	{
		if (Place.State != State)
		{
			return;
		}
		if (Place.IsState())
		{
			WriteBindings(Place, Deeper, Out);
		}
		else if (Place.IsTransition())
		{
			Out += FString::Printf(TEXT("%sTransition #%s\n%s  State = %s\n"), *Deeper, *ShortId(Place.Id), *Deeper, *LinkText(Place.Transition->State));
			Out += FClaireonPropertyText::WriteStruct(FStateTreeTransition::StaticStruct(), Place.Transition, State, Deeper + TEXT("  "), { TEXT("State"), TEXT("ID"), TEXT("Conditions") });
			WriteBindings(Place, Deeper + TEXT("  "), Out);
		}
		else
		{
			WriteNode(Place, Place.Transition ? Deeper + TEXT("  ") : Deeper, Out);
		}
	});
	for (UStateTreeState* Child : State->Children)
	{
		if (Child)
		{
			WriteState(Child, Deeper, Out);
		}
	}
}

FString FClaireonStateTreeScript::KindText(const FPlace& Place)
{
	if (!Place.Node)
	{
		return Place.IsState() ? TEXT("State") : TEXT("Transition");
	}
	// A Blueprint node is known by its class, the struct around it is always the same
	const UObject* Object = Place.Node->InstanceObject;
	if (Object)
	{
		return Object->GetClass()->IsNative() ? Object->GetClass()->GetName() : Object->GetClass()->GetPathName();
	}
	return Place.Node->Node.IsValid() ? Place.Node->Node.GetScriptStruct()->GetName() : FString();
}

void FClaireonStateTreeScript::WriteNode(const FPlace& Place, const FString& Indent, FString& Out) const
{
	const FStateTreeEditorNode& Node = *Place.Node;
	const FString Deeper = Indent + TEXT("  ");
	if (!Node.Node.IsValid())
	{
		Out += FString::Printf(TEXT("%s# empty node #%s\n"), *Indent, *ShortId(Place.Id));
		return;
	}
	const UObject* Object = Node.InstanceObject;
	Out += FString::Printf(TEXT("%s%s #%s\n"), *Indent, *KindText(Place), *ShortId(Place.Id));

	const UStruct* InstanceType = Object ? Object->GetClass() : static_cast<const UStruct*>(Node.Instance.GetScriptStruct());
	Out += FClaireonPropertyText::WriteStruct(Node.Node.GetScriptStruct(), Node.Node.GetMemory(), OwnerOf(Place), Deeper, {}, InstanceType, TEXT("Node."));
	const FStateTreeTaskBase* Task = Node.Node.GetPtr<const FStateTreeTaskBase>();
	if (Task && !Task->bTaskEnabled)
	{
		Out += Deeper + TEXT("bTaskEnabled = False\n");
	}
	if (Node.ExpressionOperand != EStateTreeExpressionOperand::And)
	{
		Out += FString::Printf(TEXT("%sExpressionOperand = %s\n"), *Deeper, *StaticEnum<EStateTreeExpressionOperand>()->GetNameStringByValue(static_cast<int64>(Node.ExpressionOperand)));
	}
	if (Node.ExpressionIndent != 0)
	{
		Out += FString::Printf(TEXT("%sExpressionIndent = %d\n"), *Deeper, Node.ExpressionIndent);
	}
	if (Object)
	{
		Out += FClaireonPropertyText::Write(Object, Deeper);
	}
	else if (Node.Instance.IsValid())
	{
		Out += FClaireonPropertyText::WriteStruct(Node.Instance.GetScriptStruct(), Node.Instance.GetMemory(), OwnerOf(Place), Deeper);
	}
	WriteBindings(Place, Deeper, Out);
}

void FClaireonStateTreeScript::WriteBindings(const FPlace& Place, const FString& Indent, FString& Out) const
{
	for (const FStateTreePropertyPathBinding& Binding : Data->EditorBindings.GetBindings())
	{
		const FPropertyBindingPath& Target = Binding.GetTargetPath();
		const FPropertyBindingPath& Source = Binding.GetSourcePath();
		FString Prefix;
		if (Place.Node && Target.GetStructID() == Place.Node->GetNodeID())
		{
			Prefix = TEXT("Node.");
		}
		else if (Place.IsState() && Target.GetStructID() == Place.State->Parameters.ID)
		{
			Prefix = TEXT("Parameters.");
		}
		else if (Target.GetStructID() != Place.Id)
		{
			continue;
		}
		if (Binding.GetPropertyFunctionNode().IsValid())
		{
			Out += FString::Printf(TEXT("%s# %s%s takes the result of a property function\n"), *Indent, *Prefix, *Target.ToString());
			continue;
		}
		const FString SourcePath = Source.ToString();
		const FString Arrow = Binding.IsOutputBinding() ? TEXT("# output binding ") : TEXT("");
		Out += FString::Printf(TEXT("%s%s%s%s <- %s%s\n"), *Indent, *Arrow, *Prefix, *Target.ToString(), *StructText(Source.GetStructID()), SourcePath.IsEmpty() ? TEXT("") : *(TEXT(".") + SourcePath));
	}
}

FString FClaireonStateTreeScript::StructText(const FGuid& StructId) const
{
	if (StructId == Data->GetRootParametersGuid())
	{
		return TEXT("Parameters");
	}
	if (Data->Schema)
	{
		for (const FStateTreeExternalDataDesc& Context : Data->Schema->GetContextDataDescs())
		{
			if (Context.ID == StructId)
			{
				return Context.Name.ToString();
			}
		}
	}
	FString Out;
	Walk([&](const FPlace& Place)
	{
		const bool bParameters = Place.IsState() && Place.State->Parameters.ID == StructId;
		const bool bEvent = (Place.IsState() && Place.State->GetEventID() == StructId) || (Place.IsTransition() && Place.Transition->GetEventID() == StructId);
		const bool bNode = Place.Node && Place.Node->GetNodeID() == StructId;
		if (Out.IsEmpty() && (Place.Id == StructId || bParameters || bEvent || bNode))
		{
			Out = TEXT("#") + ShortId(Place.Id) + (bParameters ? TEXT(".Parameters") : bEvent ? TEXT(".Event") : bNode ? TEXT(".Node") : TEXT(""));
		}
	});
	return Out.IsEmpty() ? TEXT("#removed") : Out;
}

FString FClaireonStateTreeScript::LinkText(const FStateTreeStateLink& Link) const
{
	if (Link.LinkType != EStateTreeTransitionType::GotoState)
	{
		return StaticEnum<EStateTreeTransitionType>()->GetNameStringByValue(static_cast<int64>(Link.LinkType));
	}
	FPlace Place;
	return Find(Link.ID, Place) ? TEXT("#") + ShortId(Link.ID) : FString::Printf(TEXT("None # the state '%s' was removed"), *Link.Name.ToString());
}

FString FClaireonStateTreeScript::TypeText(const FPropertyBagPropertyDesc& Desc)
{
	const UObject* Type = Desc.ValueTypeObject;
	FString Out = StaticEnum<EPropertyBagPropertyType>()->GetNameStringByValue(static_cast<int64>(Desc.ValueType)).ToLower();
	const bool bNamed = Desc.ValueType == EPropertyBagPropertyType::Enum || Desc.ValueType == EPropertyBagPropertyType::Struct || Desc.ValueType == EPropertyBagPropertyType::Object;
	if (Type)
	{
		const FString Name = Type->GetPathName().StartsWith(TEXT("/Script/")) ? Type->GetName() : Type->GetPathName();
		Out = bNamed ? Name : Out + TEXT(" ") + Name;
	}
	const EPropertyBagContainerType Container = Desc.ContainerTypes.GetFirstContainerType();
	return Out + (Container == EPropertyBagContainerType::Array ? TEXT("[]") : Container == EPropertyBagContainerType::Set ? TEXT("{}") : TEXT(""));
}

void FClaireonStateTreeScript::WriteParameters(const FInstancedPropertyBag& Bag, const UObject* Owner, const FString& Indent, FString& Out) const
{
	const UPropertyBag* Type = Bag.GetPropertyBagStruct();
	if (!Type)
	{
		return;
	}
	for (const FPropertyBagPropertyDesc& Desc : Type->GetPropertyDescs())
	{
		if (Desc.CachedProperty)
		{
			FClaireonPropertyText::WriteValue(Desc.CachedProperty, FString::Printf(TEXT("Parameters.%s:%s"), *Desc.Name.ToString(), *TypeText(Desc)), Desc.CachedProperty->ContainerPtrToValuePtr<void>(Bag.GetValue().GetMemory()), Owner, Indent, Out);
		}
	}
}

bool FClaireonStateTreeScript::Run(const FString& Script, FString& OutError)
{
	Data->Modify();
	Walk([](const FPlace& Place)
	{
		if (Place.IsState())
		{
			Place.State->Modify();
		}
		if (Place.Node && Place.Node->InstanceObject)
		{
			Place.Node->InstanceObject->Modify();
		}
	});
	const FGuid Root;
	const bool bOk = FClaireonTreeText::Run<FGuid>(Script,
		[this](const FClaireonTreeText::FNodeLine& Line, const FGuid* Above, FGuid& OutId, FString& Error)
		{
			return RunNodeLine(Line, Above, OutId, Error);
		},
		[this](const FGuid& Id, const FString& Line, FString& Error)
		{
			return RunValue(Id, Line, Error);
		},
		[this](const FString& Id, FString& Error)
		{
			return Remove(Id, Error);
		}, OutError, &Root);
	if (!bOk)
	{
		return false;
	}

	// Links come last, so the order of the lines is free
	const auto RunAll = [&](const TArray<FLater>& Lines, TFunctionRef<bool(const FLater&, FString&)> RunLine)
	{
		for (const FLater& Later : Lines)
		{
			FString Error;
			FPlace Place;
			// The script can remove a part after a line of it
			if (Find(Later.Id, Place) && !RunLine(Later, Error))
			{
				OutError = FString::Printf(TEXT("script line '%s': %s"), *Later.Line, *Error);
				return false;
			}
		}
		return true;
	};
	return RunAll(StateLinks, [this](const FLater& Later, FString& Error) { return RunStateLink(Later, Error); })
		&& RunAll(LinkedValues, [this](const FLater& Later, FString& Error)
		{
			FPlace Place;
			Find(Later.Id, Place);
			return RunParameter(Place.State, Place.State->Parameters.Parameters, TEXT("Parameters.Parameters."), Later.Line, Error);
		})
		&& RunAll(Bindings, [this](const FLater& Later, FString& Error) { return RunBinding(Later, Error); });
}

bool FClaireonStateTreeScript::RunNodeLine(const FClaireonTreeText::FNodeLine& Line, const FGuid* Above, FGuid& OutId, FString& OutError)
{
	const bool bState = Line.Class.Equals(TEXT("State"), ESearchCase::IgnoreCase);
	FPlace AbovePlace;
	if (Above && !Find(*Above, AbovePlace))
	{
		OutError = TEXT("the node above was removed");
		return false;
	}
	if (!Line.Id.IsEmpty())
	{
		FPlace Place;
		if (!FindId(Line.Id, OutId, OutError) || !Find(OutId, Place))
		{
			return false;
		}
		if (!Line.Class.IsEmpty() && !Line.Class.Equals(KindText(Place), ESearchCase::IgnoreCase))
		{
			OutError = FString::Printf(TEXT("'#%s' is a '%s', not a '%s'"), *Line.Id, *KindText(Place), *Line.Class);
			return false;
		}
		if (Place.IsState() && !Line.Name.IsEmpty() && Place.State->Name != *Line.Name)
		{
			Place.State->Name = *Line.Name;
			Changed(Place.State, TEXT("Name"));
			++ValuesSet;
		}
		// Where the part hangs now
		const FGuid Old = Place.IsState() ? (Place.State->Parent ? Place.State->Parent->ID : FGuid()) : Place.Node && Place.Transition ? Place.Transition->ID : Place.State ? Place.State->ID : FGuid();
		return (Line.Index == INDEX_NONE && (!Above || *Above == Old)) || Move(Place, Above ? Above : Old.IsValid() ? &Old : nullptr, Line.Index, OutError);
	}
	if (!Line.Name.IsEmpty() && Names.Contains(Line.Name))
	{
		OutError = FString::Printf(TEXT("the name '%s' is taken by another new node"), *Line.Name);
		return false;
	}

	if (bState)
	{
		if (Above && !AbovePlace.IsState())
		{
			OutError = TEXT("a state goes under a state, or not indented as a tree of its own");
			return false;
		}
		const FName Name = Line.Name.IsEmpty() ? FName(TEXT("New State")) : FName(*Line.Name);
		UStateTreeState& State = Above ? AbovePlace.State->AddChildState(Name) : Data->AddSubTree(Name);
		OutId = State.ID;
		if (Line.Index != INDEX_NONE && !MoveState(&State, State.Parent, Line.Index, OutError))
		{
			return false;
		}
	}
	else if (Line.Class.Equals(TEXT("Transition"), ESearchCase::IgnoreCase))
	{
		if (!Above || !AbovePlace.IsState())
		{
			OutError = TEXT("a transition has to be indented under its state");
			return false;
		}
		FStateTreeTransition Transition(EStateTreeTransitionTrigger::OnStateCompleted, EStateTreeTransitionType::None);
		Transition.ID = FGuid::NewGuid();
		OutId = Transition.ID;
		TArray<FStateTreeTransition>& Row = AbovePlace.State->Transitions;
		Row.Insert(Transition, Line.Index == INDEX_NONE ? Row.Num() : FMath::Clamp(Line.Index, 0, Row.Num()));
	}
	else
	{
		FStateTreeEditorNode Node;
		if (!MakeNode(Line.Class, OwnerOf(AbovePlace), Node, OutError))
		{
			return false;
		}
		OutId = Node.ID;
		if (!Insert(Node, Above, Line.Index, OutError))
		{
			return false;
		}
	}
	NewIds.Add(OutId);
	if (!Line.Name.IsEmpty())
	{
		Names.Add(Line.Name, OutId);
	}
	return true;
}

bool FClaireonStateTreeScript::MakeNode(const FString& Class, UObject* Outer, FStateTreeEditorNode& OutNode, FString& OutError) const
{
	FString StructError;
	ClaireonNameResolver::FNameResolveResult Found;
	UScriptStruct* Struct = Class.Contains(TEXT("/Game/")) ? nullptr : ClaireonStateTreeHelpers::ResolveNodeStruct(Class, StructError);
	UClass* NodeClass = Struct ? nullptr : ClaireonNameResolver::ResolveClassName(Class, UStateTreeNodeBlueprintBase::StaticClass(), Found);
	if (NodeClass)
	{
		Struct = NodeClass->IsChildOf<UStateTreeTaskBlueprintBase>() ? FStateTreeBlueprintTaskWrapper::StaticStruct()
			: NodeClass->IsChildOf<UStateTreeConditionBlueprintBase>() ? FStateTreeBlueprintConditionWrapper::StaticStruct()
			: NodeClass->IsChildOf<UStateTreeConsiderationBlueprintBase>() ? FStateTreeBlueprintConsiderationWrapper::StaticStruct()
			: NodeClass->IsChildOf<UStateTreeEvaluatorBlueprintBase>() ? FStateTreeBlueprintEvaluatorWrapper::StaticStruct() : nullptr;
	}
	if (!Struct || !Struct->IsChildOf(FStateTreeNodeBase::StaticStruct()))
	{
		OutError = FString::Printf(TEXT("node class '%s' not found, statetree_list_node_types shows them"), *Class);
		return false;
	}
	if (Data->Schema && !(NodeClass ? Data->Schema->IsClassAllowed(NodeClass) : Data->Schema->IsStructAllowed(Struct)))
	{
		OutError = FString::Printf(TEXT("the schema '%s' does not allow '%s'"), *Data->Schema->GetClass()->GetName(), *Class);
		return false;
	}

	OutNode.ID = FGuid::NewGuid();
	OutNode.Node.InitializeAs(Struct);
	if (FStateTreeBlueprintTaskWrapper* Task = OutNode.Node.GetMutablePtr<FStateTreeBlueprintTaskWrapper>())
	{
		Task->TaskClass = NodeClass;
	}
	else if (FStateTreeBlueprintConditionWrapper* Condition = OutNode.Node.GetMutablePtr<FStateTreeBlueprintConditionWrapper>())
	{
		Condition->ConditionClass = NodeClass;
	}
	else if (FStateTreeBlueprintConsiderationWrapper* Consideration = OutNode.Node.GetMutablePtr<FStateTreeBlueprintConsiderationWrapper>())
	{
		Consideration->ConsiderationClass = NodeClass;
	}
	else if (FStateTreeBlueprintEvaluatorWrapper* Evaluator = OutNode.Node.GetMutablePtr<FStateTreeBlueprintEvaluatorWrapper>())
	{
		Evaluator->EvaluatorClass = NodeClass;
	}

	const FStateTreeNodeBase& Base = OutNode.Node.Get<const FStateTreeNodeBase>();
	const auto MakeInstance = [Outer](const UStruct* Type, FInstancedStruct& OutStruct, TObjectPtr<UObject>& OutObject)
	{
		if (const UScriptStruct* StructType = Cast<const UScriptStruct>(Type))
		{
			OutStruct.InitializeAs(StructType);
		}
		else if (const UClass* ClassType = Cast<const UClass>(Type))
		{
			OutObject = NewObject<UObject>(Outer, ClassType, NAME_None, RF_Transactional);
		}
	};
	MakeInstance(Base.GetInstanceDataType(), OutNode.Instance, OutNode.InstanceObject);
	MakeInstance(Base.GetExecutionRuntimeDataType(), OutNode.ExecutionRuntimeData, OutNode.ExecutionRuntimeDataObject);
	return true;
}

bool FClaireonStateTreeScript::Insert(FStateTreeEditorNode& Node, const FGuid* Above, int32 Index, FString& OutError)
{
	FPlace Place;
	if (Above)
	{
		Find(*Above, Place);
	}
	const UScriptStruct* Struct = Node.Node.GetScriptStruct();
	const UStateTreeSchema* Schema = Data->Schema;
	const FString Kind = Struct->GetName();
	TArray<FStateTreeEditorNode>* Row = nullptr;
	if (Struct->IsChildOf(FStateTreeTaskBase::StaticStruct()))
	{
		if (Place.IsState() && (Place.State->Type == EStateTreeStateType::Group || Place.State->Type == EStateTreeStateType::Linked || Place.State->Type == EStateTreeStateType::LinkedAsset))
		{
			OutError = TEXT("groups and linked states have no tasks");
			return false;
		}
		if (Place.IsState() && Schema && !Schema->AllowMultipleTasks())
		{
			if (Place.State->SingleTask.Node.IsValid())
			{
				OutError = TEXT("the schema allows one task in a state, delete the old one first");
				return false;
			}
			Place.State->SingleTask = Node;
			return true;
		}
		Row = !Above ? &Data->GlobalTasks : Place.IsState() ? &Place.State->Tasks : nullptr;
		OutError = FString::Printf(TEXT("the task '%s' goes under a state, or not indented as a global task"), *Kind);
	}
	else if (Struct->IsChildOf(FStateTreeConditionBase::StaticStruct()))
	{
		const bool bAllowed = !Schema || Schema->AllowEnterConditions();
		Row = Place.IsTransition() ? &Place.Transition->Conditions : Place.IsState() && bAllowed ? &Place.State->EnterConditions : nullptr;
		OutError = bAllowed ? FString::Printf(TEXT("the condition '%s' goes under a state or a transition"), *Kind) : TEXT("the schema does not allow enter conditions");
	}
	else if (Struct->IsChildOf(FStateTreeConsiderationBase::StaticStruct()))
	{
		const bool bAllowed = !Schema || Schema->AllowUtilityConsiderations();
		Row = Place.IsState() && bAllowed ? &Place.State->Considerations : nullptr;
		OutError = bAllowed ? FString::Printf(TEXT("the consideration '%s' goes under a state"), *Kind) : TEXT("the schema does not allow considerations");
	}
	else if (Struct->IsChildOf(FStateTreeEvaluatorBase::StaticStruct()))
	{
		const bool bAllowed = !Schema || Schema->AllowEvaluators();
		Row = !Above && bAllowed ? &Data->Evaluators : nullptr;
		OutError = bAllowed ? FString::Printf(TEXT("the evaluator '%s' belongs to the whole tree, do not indent it"), *Kind) : TEXT("the schema does not allow evaluators");
	}
	else
	{
		OutError = FString::Printf(TEXT("'%s' is no task, condition, consideration or evaluator"), *Kind);
	}
	if (!Row)
	{
		return false;
	}
	Row->Insert(Node, Index == INDEX_NONE ? Row->Num() : FMath::Clamp(Index, 0, Row->Num()));
	return true;
}

bool FClaireonStateTreeScript::MoveState(UStateTreeState* State, UStateTreeState* NewParent, int32 Index, FString& OutError)
{
	for (const UStateTreeState* Up = NewParent; Up; Up = Up->Parent)
	{
		if (Up == State)
		{
			OutError = TEXT("a state cannot go under itself");
			return false;
		}
	}
	(State->Parent ? State->Parent->Children : Data->SubTrees).Remove(State);
	UObject* Outer = NewParent ? static_cast<UObject*>(NewParent) : Data;
	if (State->GetOuter() != Outer)
	{
		State->Rename(nullptr, Outer, REN_DontCreateRedirectors);
	}
	State->Parent = NewParent;
	TArray<TObjectPtr<UStateTreeState>>& Row = NewParent ? NewParent->Children : Data->SubTrees;
	Row.Insert(State, Index == INDEX_NONE ? Row.Num() : FMath::Clamp(Index, 0, Row.Num()));
	return true;
}

bool FClaireonStateTreeScript::Move(const FPlace& Place, const FGuid* Above, int32 Index, FString& OutError)
{
	FPlace NewAbove;
	if (Above)
	{
		Find(*Above, NewAbove);
	}
	if (Place.IsState())
	{
		OutError = TEXT("a state goes under a state");
		return (!Above || NewAbove.IsState()) && MoveState(Place.State, NewAbove.State, Index, OutError);
	}
	if (Place.IsTransition())
	{
		if (!NewAbove.IsState())
		{
			OutError = TEXT("a transition goes under a state");
			return false;
		}
		const FStateTreeTransition Transition = *Place.Transition;
		Place.State->Transitions.RemoveAt(Place.Index);
		TArray<FStateTreeTransition>& Row = NewAbove.State->Transitions;
		Row.Insert(Transition, Index == INDEX_NONE ? Row.Num() : FMath::Clamp(Index, 0, Row.Num()));
		return true;
	}
	FStateTreeEditorNode Node = *Place.Node;
	if (Place.Row)
	{
		Place.Row->RemoveAt(Place.Index);
	}
	else
	{
		Place.State->SingleTask.Reset();
	}
	UObject* Outer = OwnerOf(NewAbove);
	for (UObject* Object : { Node.InstanceObject.Get(), Node.ExecutionRuntimeDataObject.Get() })
	{
		if (Object && Object->GetOuter() != Outer)
		{
			Object->Rename(nullptr, Outer, REN_DontCreateRedirectors);
		}
	}
	return Insert(Node, Above, Index, OutError);
}

bool FClaireonStateTreeScript::Remove(const FString& Text, FString& OutError)
{
	FGuid Id;
	FPlace Place;
	if (!FindId(Text, Id, OutError) || !Find(Id, Place))
	{
		return false;
	}
	if (Place.IsState())
	{
		(Place.State->Parent ? Place.State->Parent->Children : Data->SubTrees).Remove(Place.State);
	}
	else if (Place.IsTransition())
	{
		Place.State->Transitions.RemoveAt(Place.Index);
	}
	else if (Place.Row)
	{
		Place.Row->RemoveAt(Place.Index);
	}
	else
	{
		Place.State->SingleTask.Reset();
	}
	NewIds.Remove(Id);
	++Removed;
	return true;
}

void FClaireonStateTreeScript::Changed(UStateTreeState* State, const FString& Property)
{
	FProperty* Found = State->GetClass()->FindPropertyByName(*Property);
	FEditPropertyChain Chain;
	Chain.AddHead(Found);
	Chain.SetActivePropertyNode(Found);
	Chain.SetActiveMemberPropertyNode(Found);
	FPropertyChangedEvent Event(Found, EPropertyChangeType::ValueSet);
	Event.SetActiveMemberProperty(Found);
	FPropertyChangedChainEvent ChainEvent(Chain, Event);
	State->PostEditChangeChainProperty(ChainEvent);
}

bool FClaireonStateTreeScript::RunValue(const FGuid& Id, const FString& Line, FString& OutError)
{
	const bool bDelete = Line.StartsWith(TEXT("del "));
	if (!bDelete && FClaireonTreeText::IsLink(Line))
	{
		if (!Id.IsValid())
		{
			OutError = TEXT("a binding has to be indented under its node");
			return false;
		}
		Bindings.Add({ Id, Line });
		return true;
	}
	const FString Body = bDelete ? Line.Mid(4).TrimStart() : Line;
	const FString Name = Head(Body);
	++ValuesSet;
	if (!Id.IsValid())
	{
		FInstancedPropertyBag* Bag = RootParameters();
		return Name == TEXT("Parameters") && Bag ? RunParameter(Data, *Bag, TEXT("RootParameterPropertyBag."), Line, OutError) : FClaireonPropertyText::Apply(Data, Line, OutError);
	}

	FPlace Place;
	if (!Find(Id, Place))
	{
		OutError = TEXT("the node of this line was removed");
		return false;
	}
	if ((Place.IsState() && Name == TEXT("LinkedSubtree")) || (Place.IsTransition() && Name == TEXT("State")))
	{
		StateLinks.Add({ Id, Line });
		return true;
	}
	if (Place.IsState())
	{
		if (Name == TEXT("Parameters"))
		{
			// The parameters of a linked state come with the link
			if (Place.State->Type == EStateTreeStateType::Linked || Place.State->Type == EStateTreeStateType::LinkedAsset)
			{
				LinkedValues.Add({ Id, Line });
				return true;
			}
			return RunParameter(Place.State, Place.State->Parameters.Parameters, TEXT("Parameters.Parameters."), Line, OutError);
		}
		for (const TCHAR* Closed : { TEXT("ID"), TEXT("Children"), TEXT("Parent"), TEXT("Tasks"), TEXT("SingleTask"), TEXT("EnterConditions"), TEXT("Considerations"), TEXT("Transitions") })
		{
			if (Name == Closed)
			{
				OutError = FString::Printf(TEXT("'%s' is not set as a value, write the nodes under the state"), Closed);
				return false;
			}
		}
		const EStateTreeStateType OldType = Place.State->Type;
		if (!FClaireonPropertyText::Apply(Place.State, Line, OutError))
		{
			return false;
		}
		if (OldType != Place.State->Type || Name == TEXT("LinkedAsset"))
		{
			Changed(Place.State, Name);
		}
		return true;
	}

	FString Path = Place.Path + TEXT(".");
	FString Rest = Body;
	if (Place.Node && Name != TEXT("ExpressionOperand") && Name != TEXT("ExpressionIndent"))
	{
		const UObject* Object = Place.Node->InstanceObject;
		const UStruct* Instance = Object ? Object->GetClass() : static_cast<const UStruct*>(Place.Node->Instance.GetScriptStruct());
		const UStruct* Struct = Place.Node->Node.GetScriptStruct();
		if (Rest.RemoveFromStart(TEXT("Node.")) || !Instance || !Instance->FindPropertyByName(*Name))
		{
			if (!Struct || !Struct->FindPropertyByName(*Head(Rest)))
			{
				TArray<FString> Known;
				for (const UStruct* Type : { Instance, Struct })
				{
					for (TFieldIterator<FProperty> It(Type); Type && It; ++It)
					{
						if (It->HasAnyPropertyFlags(CPF_Edit))
						{
							Known.Add(It->GetName());
						}
					}
				}
				OutError = FString::Printf(TEXT("property '%s' not found. Properties: %s"), *Head(Rest), *FString::Join(Known, TEXT(", ")));
				return false;
			}
			Path += TEXT("Node.");
		}
		else
		{
			Path += Object ? TEXT("InstanceObject.") : TEXT("Instance.");
		}
	}
	return FClaireonPropertyText::Apply(OwnerOf(Place), (bDelete ? TEXT("del ") : TEXT("")) + Path + Rest, OutError);
}

bool FClaireonStateTreeScript::ParseType(const FString& Text, FName Name, FPropertyBagPropertyDesc& Out, FString& OutError)
{
	FString Type = Text.TrimStartAndEnd();
	const EPropertyBagContainerType Container = Type.RemoveFromEnd(TEXT("[]")) ? EPropertyBagContainerType::Array : Type.RemoveFromEnd(TEXT("{}")) ? EPropertyBagContainerType::Set : EPropertyBagContainerType::None;
	const UEnum* Kinds = StaticEnum<EPropertyBagPropertyType>();
	FString Kind;
	FString Object;
	if (!Type.Split(TEXT(" "), &Kind, &Object))
	{
		Kind = Type;
	}
	Kind = Kind.Equals(TEXT("int"), ESearchCase::IgnoreCase) ? TEXT("int32") : *Kind;
	const int64 Value = Kinds->GetValueByNameString(Kind);
	if (Value != INDEX_NONE && Object.IsEmpty() && Value != static_cast<int64>(EPropertyBagPropertyType::None))
	{
		Out = FPropertyBagPropertyDesc(Name, Container, static_cast<EPropertyBagPropertyType>(Value));
		return true;
	}

	const FString ObjectName = Object.IsEmpty() ? Type : Object.TrimStart();
	const UObject* Found = nullptr;
	if (ObjectName.StartsWith(TEXT("/")))
	{
		Found = LoadObject<UObject>(nullptr, *ObjectName);
	}
	if (!Found && Object.IsEmpty())
	{
		Found = FindFirstObject<UScriptStruct>(*ObjectName, EFindFirstObjectOptions::NativeFirst);
		Found = Found ? Found : FindFirstObject<UEnum>(*ObjectName, EFindFirstObjectOptions::NativeFirst);
	}
	if (!Found)
	{
		ClaireonNameResolver::FNameResolveResult Result;
		Found = ClaireonNameResolver::ResolveClassName(ObjectName, UObject::StaticClass(), Result);
	}
	if (!Found || (!Object.IsEmpty() && Value == INDEX_NONE))
	{
		OutError = FString::Printf(TEXT("type '%s' not found, use bool, int32, float, name, string, a struct, an enum, a class, 'class Actor', or any of them with []"), *Type);
		return false;
	}
	const EPropertyBagPropertyType Resolved = !Object.IsEmpty() ? static_cast<EPropertyBagPropertyType>(Value)
		: Found->IsA<UScriptStruct>() ? EPropertyBagPropertyType::Struct
		: Found->IsA<UEnum>() ? EPropertyBagPropertyType::Enum : EPropertyBagPropertyType::Object;
	Out = FPropertyBagPropertyDesc(Name, Container, Resolved, Found);
	return true;
}

bool FClaireonStateTreeScript::RunParameter(UObject* Owner, FInstancedPropertyBag& Bag, const FString& BagPath, const FString& Line, FString& OutError)
{
	UStateTreeState* State = Cast<UStateTreeState>(Owner);
	const bool bLinked = State && (State->Type == EStateTreeStateType::Linked || State->Type == EStateTreeStateType::LinkedAsset);
	const bool bDelete = Line.StartsWith(TEXT("del "));
	FString Body = bDelete ? Line.Mid(4).TrimStart() : Line;
	Body.RemoveFromStart(TEXT("Parameters."));
	if (bDelete && !Body.Contains(TEXT("[")))
	{
		OutError = bLinked ? TEXT("the parameters of a linked state come from its target") : *FString::Printf(TEXT("parameter '%s' not found"), *Body);
		return !bLinked && Bag.RemovePropertyByName(*Body.TrimEnd()) == EPropertyBagAlterationResult::Success;
	}

	int32 Equals = INDEX_NONE;
	int32 Colon = INDEX_NONE;
	Body.FindChar(TEXT('='), Equals);
	if (Body.FindChar(TEXT(':'), Colon) && Colon < Equals)
	{
		const FName Name(*Body.Left(Colon).TrimEnd());
		const int32 Operator = Body[Equals - 1] == TEXT('+') ? Equals - 1 : Equals;
		FPropertyBagPropertyDesc Desc;
		if (!ParseType(Body.Mid(Colon + 1, Operator - Colon - 1), Name, Desc, OutError))
		{
			return false;
		}
		const FPropertyBagPropertyDesc* Old = Bag.FindPropertyDescByName(Name);
		if (!bLinked && (!Old || TypeText(*Old) != TypeText(Desc)) && Bag.AddProperties({ Desc }) != EPropertyBagAlterationResult::Success)
		{
			OutError = FString::Printf(TEXT("parameter '%s' was not added"), *Name.ToString());
			return false;
		}
		Body = Name.ToString() + TEXT(" ") + Body.Mid(Operator);
	}
	const FPropertyBagPropertyDesc* Desc = Bag.FindPropertyDescByName(*Head(Body));
	if (!Desc)
	{
		OutError = FString::Printf(TEXT("parameter '%s' not found%s"), *Head(Body), bLinked ? TEXT(" in the target of the link") : TEXT(", a new one needs a type, like 'Parameters.Speed:float = 3'"));
		return false;
	}
	if (bLinked)
	{
		State->SetParametersPropertyOverridden(Desc->ID, true);
	}
	return FClaireonPropertyText::Apply(Owner, (bDelete ? TEXT("del ") : TEXT("")) + BagPath + Body, OutError);
}

bool FClaireonStateTreeScript::RunStateLink(const FLater& Link, FString& OutError)
{
	FPlace Place;
	Find(Link.Id, Place);
	FString Name;
	FString Value;
	Link.Line.Split(TEXT("="), &Name, &Value);
	Value.TrimStartAndEndInline();
	FStateTreeStateLink NewLink;
	if (Value.StartsWith(TEXT("#")))
	{
		FGuid Id;
		FPlace Target;
		if (!FindId(Value.Mid(1), Id, OutError) || !Find(Id, Target))
		{
			return false;
		}
		if (!Target.IsState())
		{
			OutError = FString::Printf(TEXT("'%s' is not a state"), *Value);
			return false;
		}
		NewLink = Target.State->GetLinkToState();
	}
	else
	{
		const int64 Type = StaticEnum<EStateTreeTransitionType>()->GetValueByNameString(Value);
		if (Type == INDEX_NONE || Type == static_cast<int64>(EStateTreeTransitionType::GotoState))
		{
			OutError = FString::Printf(TEXT("value '%s' is not '#state', None, Succeeded, Failed, NextState or NextSelectableState"), *Value);
			return false;
		}
		NewLink = FStateTreeStateLink(static_cast<EStateTreeTransitionType>(Type));
	}
	if (Place.IsTransition())
	{
		Place.Transition->State = NewLink;
		return true;
	}
	Place.State->LinkedSubtree = NewLink;
	Changed(Place.State, TEXT("LinkedSubtree"));
	return true;
}

bool FClaireonStateTreeScript::ParseStruct(const FString& Text, FGuid& OutStructId, FString& OutPath, FString& OutError) const
{
	if (Text.StartsWith(TEXT("#")))
	{
		FString Id;
		if (!Text.Mid(1).Split(TEXT("."), &Id, &OutPath))
		{
			Id = Text.Mid(1);
		}
		FPlace Place;
		if (!FindId(Id, OutStructId, OutError) || !Find(OutStructId, Place))
		{
			return false;
		}
		const auto Part = [&OutPath](const TCHAR* Name)
		{
			const bool bWhole = OutPath == Name;
			if (bWhole)
			{
				OutPath.Reset();
			}
			return bWhole || OutPath.RemoveFromStart(FString(Name) + TEXT("."));
		};
		if (Place.IsState())
		{
			if (Part(TEXT("Event")))
			{
				OutStructId = Place.State->GetEventID();
				return true;
			}
			OutStructId = Place.State->Parameters.ID;
			OutError = TEXT("a state gives '#id.Parameters.Name' or '#id.Event'");
			return Part(TEXT("Parameters"));
		}
		if (Place.IsTransition())
		{
			OutStructId = Place.Transition->GetEventID();
			OutError = TEXT("a transition gives '#id.Event'");
			return Part(TEXT("Event"));
		}
		if (Part(TEXT("Node")))
		{
			OutStructId = Place.Node->GetNodeID();
		}
		return true;
	}

	TMap<FString, FGuid> Known;
	Known.Add(TEXT("Parameters"), Data->GetRootParametersGuid());
	if (Data->Schema)
	{
		for (const FStateTreeExternalDataDesc& Context : Data->Schema->GetContextDataDescs())
		{
			Known.Add(Context.Name.ToString(), Context.ID);
		}
	}
	int32 Longest = 0;
	for (const TPair<FString, FGuid>& Pair : Known)
	{
		const int32 Length = Pair.Key.Len();
		if (Length > Longest && Text.StartsWith(Pair.Key) && (Text.Len() == Length || Text[Length] == TEXT('.')))
		{
			Longest = Length;
			OutStructId = Pair.Value;
			OutPath = Text.Mid(Length + 1);
		}
	}
	TArray<FString> KnownNames;
	Known.GenerateKeyArray(KnownNames);
	OutError = FString::Printf(TEXT("source '%s' not found, use '#id.Property' or: %s"), *Text, *FString::Join(KnownNames, TEXT(", ")));
	return Longest > 0;
}

bool FClaireonStateTreeScript::RunBinding(const FLater& Link, FString& OutError)
{
	FPlace Place;
	Find(Link.Id, Place);
	FString Target;
	FString Source;
	Link.Line.Split(TEXT("<-"), &Target, &Source);
	Target.TrimStartAndEndInline();
	Source.TrimStartAndEndInline();

	FGuid TargetId = Place.Id;
	if (Place.Node && Target.RemoveFromStart(TEXT("Node.")))
	{
		TargetId = Place.Node->GetNodeID();
	}
	else if (Place.IsState())
	{
		TargetId = Place.State->Parameters.ID;
		if (!Target.RemoveFromStart(TEXT("Parameters.")))
		{
			OutError = TEXT("a state takes bindings for its parameters only, 'Parameters.Name <- source'");
			return false;
		}
	}
	TMap<FGuid, const FPropertyBindingDataView> Values;
	Data->GetAllStructValues(Values);
	const auto Resolve = [&Values](const FGuid& Id, const FString& Path, FPropertyBindingPath& OutPath, const FProperty*& OutProperty, FString& Error)
	{
		OutPath = FPropertyBindingPath(Id);
		TArray<FPropertyBindingPathIndirection> Steps;
		const FPropertyBindingDataView* View = Values.Find(Id);
		if (!View || (!Path.IsEmpty() && !OutPath.FromString(Path)))
		{
			Error = FString::Printf(TEXT("path '%s' cannot be read"), *Path);
			return false;
		}
		OutPath.UpdateSegmentsFromValue(*View);
		if (!Path.IsEmpty() && !OutPath.ResolveIndirectionsWithValue(*View, Steps, &Error))
		{
			return false;
		}
		OutProperty = Steps.Num() > 0 ? Steps.Last().GetProperty() : nullptr;
		return true;
	};
	FPropertyBindingPath TargetPath;
	const FProperty* TargetProperty = nullptr;
	if (!Resolve(TargetId, Target, TargetPath, TargetProperty, OutError))
	{
		OutError = FString::Printf(TEXT("property '%s' not found: %s"), *Target, *OutError);
		return false;
	}
	++ValuesSet;
	if (Source == TEXT("None"))
	{
		Data->EditorBindings.RemoveBindings(TargetPath);
		return true;
	}

	FGuid SourceId;
	FString SourceText;
	FPropertyBindingPath SourcePath;
	const FProperty* SourceProperty = nullptr;
	if (!ParseStruct(Source, SourceId, SourceText, OutError))
	{
		return false;
	}
	TArray<TInstancedStruct<FPropertyBindingBindableStructDescriptor>> Reachable;
	Data->GetBindableStructs(TargetId, Reachable);
	TArray<FString> ReachableNames;
	bool bReachable = false;
	for (const TInstancedStruct<FPropertyBindingBindableStructDescriptor>& Desc : Reachable)
	{
		bReachable |= Desc.Get().ID == SourceId;
		ReachableNames.Add(StructText(Desc.Get().ID));
	}
	if (!bReachable)
	{
		OutError = FString::Printf(TEXT("'%s' is not available here, only what runs before the node: %s"), *Source, *FString::Join(ReachableNames, TEXT(", ")));
		return false;
	}
	if (!Resolve(SourceId, SourceText, SourcePath, SourceProperty, OutError))
	{
		OutError = FString::Printf(TEXT("property '%s' not found: %s"), *Source, *OutError);
		return false;
	}
	// Struct targets can have rules of their own, the compiler checks them
	if (SourceProperty && TargetProperty && !TargetProperty->IsA<FStructProperty>() && UE::PropertyBinding::GetPropertyCompatibility(SourceProperty, TargetProperty) == UE::PropertyBinding::EPropertyCompatibility::Incompatible)
	{
		OutError = FString::Printf(TEXT("cannot connect: '%s' is %s, '%s' is %s"), *Source, *SourceProperty->GetCPPType(), *Target, *TargetProperty->GetCPPType());
		return false;
	}
	if (Place.IsState() && Place.State->Parameters.bFixedLayout)
	{
		if (const FPropertyBagPropertyDesc* Desc = Place.State->Parameters.Parameters.FindPropertyDescByName(*Head(Target)))
		{
			Place.State->SetParametersPropertyOverridden(Desc->ID, true);
		}
	}
	Data->EditorBindings.AddBinding(SourcePath, TargetPath);
	return true;
}

void FClaireonStateTreeScript::Finish()
{
	UStateTreeEditingSubsystem::ValidateStateTree(Tree);
	Tree->MarkPackageDirty();
	const UStateTreeEditingSubsystem* Subsystem = GEditor->GetEditorSubsystem<UStateTreeEditingSubsystem>();
	if (const TSharedPtr<FStateTreeViewModel> Model = Subsystem ? Subsystem->FindViewModel(Tree) : nullptr)
	{
		Model->NotifyAssetChangedExternally();
	}
}

FString FClaireonStateTreeScript::Report() const
{
	FString Out = FString::Printf(TEXT("%d node(s) added, %d value(s) set, %d node(s) removed"), NewIds.Num(), ValuesSet, Removed);
	for (const FGuid& Id : NewIds)
	{
		FPlace Place;
		if (Find(Id, Place))
		{
			const FString* Name = Names.FindKey(Id);
			const FString Kind = Place.IsState() ? Place.State->Name.ToString() : KindText(Place);
			Out += FString::Printf(TEXT("\n%s #%s"), Name ? **Name : *Kind, *ShortId(Id));
		}
	}
	return Out;
}
