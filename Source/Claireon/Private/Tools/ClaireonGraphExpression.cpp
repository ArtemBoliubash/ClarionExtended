// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonGraphExpression.h"
#include "Tools/ClaireonAnimNodeText.h"

#include "ClaireonBlueprintHelpers.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_BreakStruct.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CallParentFunction.h"
#include "K2Node_EnumEquality.h"
#include "K2Node_EnumInequality.h"
#include "K2Node_Knot.h"
#include "K2Node_Self.h"
#include "K2Node_VariableGet.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet/KismetStringLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"

FString FClaireonGraphExpression::OfPin(const UEdGraphPin* Input, TArray<UEdGraphNode*>& OutNodes)
{
	if (!Input || Input->Direction != EGPD_Input || Input->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec)
	{
		return FString();
	}
	TArray<UEdGraphNode*> Used;
	const UEdGraphPin* Source = FindSource(Input, Used);
	FString Text;
	if (!Source || !WriteNode(Source, Or, Text, Used))
	{
		return FString();
	}
	OutNodes.Append(Used);
	return Text;
}

FString FClaireonGraphExpression::NodeId(const UEdGraphNode* Node)
{
	const FString Digits = Node->NodeGuid.ToString(EGuidFormats::Digits);
	const FString Short = Digits.Left(8);
	for (const UEdGraphNode* Other : Node->GetGraph()->Nodes)
	{
		if (Other && Other != Node && Other->NodeGuid.A == Node->NodeGuid.A)
		{
			return Digits;
		}
	}
	return Short;
}

FString FClaireonGraphExpression::TypeName(const FEdGraphPinType& Type)
{
	const UObject* Object = Type.PinSubCategoryObject.Get();
	FString Name = Type.PinCategory.ToString();
	if (Type.PinCategory == UEdGraphSchema_K2::PC_Real)
	{
		Name = Type.PinSubCategory == UEdGraphSchema_K2::PC_Float ? TEXT("float") : TEXT("double");
	}
	else if (Object)
	{
		Name = Object->GetName();
		if (Type.PinCategory == UEdGraphSchema_K2::PC_Class)
		{
			Name = TEXT("Class<") + Name + TEXT(">");
		}
		else if (Type.PinCategory == UEdGraphSchema_K2::PC_SoftClass)
		{
			Name = TEXT("SoftClass<") + Name + TEXT(">");
		}
		else if (Type.PinCategory == UEdGraphSchema_K2::PC_SoftObject)
		{
			Name = TEXT("SoftObject<") + Name + TEXT(">");
		}
	}
	if (Type.IsArray())
	{
		return TEXT("Array<") + Name + TEXT(">");
	}
	if (Type.IsSet())
	{
		return TEXT("Set<") + Name + TEXT(">");
	}
	return Name;
}

bool FClaireonGraphExpression::IsIdentifier(const FString& Text)
{
	static const TSet<FString> Words = { TEXT("true"), TEXT("false"), TEXT("None"), TEXT("self"), TEXT("and"), TEXT("or"), TEXT("not"), TEXT("to"), TEXT("in") };
	if (Text.IsEmpty() || FChar::IsDigit(Text[0]) || Words.Contains(Text))
	{
		return false;
	}
	for (const TCHAR C : Text)
	{
		if (!FChar::IsAlnum(C) && C != TEXT('_'))
		{
			return false;
		}
	}
	return true;
}

const UEdGraphPin* FClaireonGraphExpression::FindSource(const UEdGraphPin* Input, TArray<UEdGraphNode*>& OutNodes)
{
	while (Input && Input->LinkedTo.Num() == 1)
	{
		const UEdGraphPin* Source = Input->LinkedTo[0];
		UK2Node_Knot* Knot = Source ? Cast<UK2Node_Knot>(Source->GetOwningNodeUnchecked()) : nullptr;
		if (!Knot)
		{
			return Source;
		}
		// A reroute node shared by several wires stays
		if (Source->LinkedTo.Num() == 1)
		{
			OutNodes.Add(Knot);
		}
		Input = Knot->GetInputPin();
	}
	return nullptr;
}

bool FClaireonGraphExpression::WriteInput(const UEdGraphPin* Input, int32 Level, FString& Out, TArray<UEdGraphNode*>& OutNodes)
{
	if (Input->LinkedTo.IsEmpty())
	{
		return WriteLiteral(Input, Out);
	}
	TArray<UEdGraphNode*> Used;
	const UEdGraphPin* Source = FindSource(Input, Used);
	if (!Source)
	{
		return false;
	}
	FString Text;
	if (WriteNode(Source, Level, Text, Used))
	{
		Out += Text;
		OutNodes.Append(Used);
		return true;
	}
	// The source keeps its own line, only its pin is named here
	const FString Pin = Source->PinName.ToString();
	Out += NodeId(Source->GetOwningNode()) + TEXT(".") + (IsIdentifier(Pin) ? Pin : TEXT("\"") + Pin + TEXT("\""));
	return true;
}

bool FClaireonGraphExpression::WriteLiteral(const UEdGraphPin* Input, FString& Out)
{
	const FName Category = Input->PinType.PinCategory;
	const FString Value = Input->DefaultValue;
	if (Input->PinType.IsContainer() || Category == UEdGraphSchema_K2::PC_Wildcard || Category == UEdGraphSchema_K2::PC_Text)
	{
		return false;
	}
	if (Category == UEdGraphSchema_K2::PC_Real)
	{
		Out += Value.Contains(TEXT("e")) ? Value : FString::SanitizeFloat(FCString::Atod(*Value), 0);
		return true;
	}
	if (Category == UEdGraphSchema_K2::PC_Boolean)
	{
		Out += Value.ToBool() ? TEXT("true") : TEXT("false");
		return true;
	}
	if (Category == UEdGraphSchema_K2::PC_Int || Category == UEdGraphSchema_K2::PC_Int64)
	{
		Out += Value.IsEmpty() ? TEXT("0") : *Value;
		return true;
	}
	if (Category == UEdGraphSchema_K2::PC_Byte && (Value.IsNumeric() || IsIdentifier(Value)))
	{
		Out += Value;
		return true;
	}
	const FString Text = Input->DefaultObject ? Input->DefaultObject->GetPathName() : Value;
	const bool bObject = Category == UEdGraphSchema_K2::PC_Object || Category == UEdGraphSchema_K2::PC_Class || Category == UEdGraphSchema_K2::PC_Interface;
	Out += bObject && Text.IsEmpty() ? FString(TEXT("None")) : TEXT("\"") + Text.ReplaceCharWithEscapedChar() + TEXT("\"");
	return true;
}

bool FClaireonGraphExpression::WriteOperator(const TCHAR* Symbol, int32 Own, int32 Level, const TArray<const UEdGraphPin*>& Inputs, FString& Out, TArray<UEdGraphNode*>& OutNodes)
{
	FString Text;
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		if (Index > 0)
		{
			Text += FString::Printf(TEXT(" %s "), Symbol);
		}
		// a - b - c is (a - b) - c, the rest gets brackets where it needs them
		const bool bLeftSum = Index == 0 && (Own == Sum || Own == Product);
		if (!WriteInput(Inputs[Index], bLeftSum ? Own : Own + 1, Text, OutNodes))
		{
			return false;
		}
	}
	Out += Own < Level ? TEXT("(") + Text + TEXT(")") : Text;
	return true;
}

bool FClaireonGraphExpression::WriteCall(const UK2Node_CallFunction* Call, const UFunction* Function, const TArray<const UEdGraphPin*>& Inputs, FString& Out, TArray<UEdGraphNode*>& OutNodes)
{
	const UClass* Owner = Function->GetOuterUClass();
	const UEdGraphPin* Self = Call->FindPin(UEdGraphSchema_K2::PN_Self);
	const bool bTarget = Self && !Self->LinkedTo.IsEmpty();
	FString Name = Function->GetName();
	FString Short = Name;
	Short.RemoveFromStart(TEXT("K2_"));
	if (bTarget)
	{
		if (!WriteInput(Self, Postfix, Out, OutNodes))
		{
			return false;
		}
		Out += TEXT(".") + (Owner->FindFunctionByName(FName(*Short)) ? Name : Short);
	}
	else
	{
		// The bare name is enough when it leads back to the same function
		const auto IsFoundBy = [Call, Function](const FString& Bare)
		{
			const UFunction* Found = ClaireonBlueprintHelpers::FindBareFunction(Call->GetBlueprint(), Bare);
			return Found && Found->GetFName() == Function->GetFName() && (Found == Function || !Function->HasAnyFunctionFlags(FUNC_Static));
		};
		if (IsFoundBy(Short))
		{
			Out += Short;
		}
		else if (IsFoundBy(Name))
		{
			Out += Name;
		}
		else if (Function->HasAnyFunctionFlags(FUNC_Static))
		{
			Out += Owner->GetName() + TEXT(".") + Name;
		}
		else
		{
			return false;
		}
	}

	Out += TEXT("(");
	bool bNamed = false;
	bool bFirst = true;
	for (const UEdGraphPin* Input : Inputs)
	{
		if (Input->LinkedTo.IsEmpty() && Input->DoesDefaultValueMatchAutogenerated())
		{
			bNamed = true;
			continue;
		}
		if (!bFirst)
		{
			Out += TEXT(", ");
		}
		bFirst = false;
		if (bNamed)
		{
			const FString Pin = Input->PinName.ToString();
			Out += (IsIdentifier(Pin) ? Pin : TEXT("\"") + Pin + TEXT("\"")) + TEXT("=");
		}
		if (!WriteInput(Input, Or, Out, OutNodes))
		{
			return false;
		}
	}
	Out += TEXT(")");
	return true;
}

bool FClaireonGraphExpression::WriteNode(const UEdGraphPin* Output, int32 Level, FString& Out, TArray<UEdGraphNode*>& OutNodes)
{
	UK2Node* Node = Cast<UK2Node>(Output->GetOwningNodeUnchecked());
	if (!Node || !Node->IsNodePure() || !Node->NodeComment.IsEmpty() || Output->LinkedTo.Num() != 1 || !Output->SubPins.IsEmpty() || Output->ParentPin)
	{
		return false;
	}
	TArray<const UEdGraphPin*> Inputs;
	const UEdGraphPin* FirstOutput = nullptr;
	for (const UEdGraphPin* Pin : Node->Pins)
	{
		if (Pin != Output && Pin->Direction == EGPD_Output && !Pin->LinkedTo.IsEmpty())
		{
			return false;
		}
		if (Pin->bHidden)
		{
			continue;
		}
		if (Pin->ParentPin || !Pin->SubPins.IsEmpty())
		{
			return false;
		}
		if (Pin->Direction == EGPD_Input && Pin->PinName != UEdGraphSchema_K2::PN_Self)
		{
			Inputs.Add(Pin);
		}
		else if (Pin->Direction == EGPD_Output && !FirstOutput)
		{
			FirstOutput = Pin;
		}
	}
	const UEdGraphPin* Return = Node->FindPin(UEdGraphSchema_K2::PN_ReturnValue, EGPD_Output);
	const bool bMainOutput = Output == (Return ? Return : FirstOutput);
	const bool bWired = Inputs.ContainsByPredicate([](const UEdGraphPin* Pin) { return !Pin->LinkedTo.IsEmpty(); });

	// Nothing is reported back unless the whole node could be written
	FString Text;
	TArray<UEdGraphNode*> Used;
	bool bWritten = false;
	const auto WriteMember = [&](const UEdGraphPin* Base, const FString& Name)
	{
		if (!IsIdentifier(Name) || !Base || Base->LinkedTo.IsEmpty() || !WriteInput(Base, Postfix, Text, Used))
		{
			return false;
		}
		Text += TEXT(".") + Name;
		return true;
	};

	if (const UK2Node_VariableGet* Get = Cast<UK2Node_VariableGet>(Node))
	{
		const FString Name = Get->VariableReference.GetMemberName().ToString();
		if (Get->VariableReference.IsSelfContext() || Get->VariableReference.IsLocalScope())
		{
			Text = Name;
			bWritten = IsIdentifier(Name) && !Name.IsNumeric();
		}
		else
		{
			bWritten = WriteMember(Node->FindPin(UEdGraphSchema_K2::PN_Self), Name);
		}
	}
	else if (const FString Access = FClaireonAnimNodeText::AccessPath(Node); !Access.IsEmpty())
	{
		bool bPlain = true;
		for (const TCHAR C : Access)
		{
			bPlain &= FChar::IsAlnum(C) || C == TEXT('_') || C == TEXT('.');
		}
		Text = TEXT("access(") + (bPlain ? Access : TEXT("\"") + Access + TEXT("\"")) + TEXT(")");
		bWritten = true;
	}
	else if (Node->IsA<UK2Node_Self>())
	{
		Text = TEXT("self");
		bWritten = true;
	}
	else if (Node->IsA<UK2Node_EnumEquality>())
	{
		bWritten = bWired && Inputs.Num() == 2 && WriteOperator(Node->IsA<UK2Node_EnumInequality>() ? TEXT("!=") : TEXT("=="), Compare, Level, Inputs, Text, Used);
	}
	else if (Node->IsA<UK2Node_BreakStruct>())
	{
		const FString Friendly = Output->PinFriendlyName.ToString();
		bWritten = Inputs.Num() == 1 && WriteMember(Inputs[0], IsIdentifier(Friendly) ? Friendly : Output->PinName.ToString());
	}
	else if (const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node))
	{
		const UFunction* Function = Call->GetTargetFunction();
		if (!Function || Node->IsA<UK2Node_CallParentFunction>())
		{
			return false;
		}
		const FString Name = Function->GetName();
		struct FOperator
		{
			const TCHAR* Function;
			const TCHAR* Symbol;
			int32 Own;
		};
		static const FOperator Operators[] = {
			{ TEXT("Add"), TEXT("+"), Sum }, { TEXT("Subtract"), TEXT("-"), Sum }, { TEXT("Multiply"), TEXT("*"), Product }, { TEXT("Divide"), TEXT("/"), Product },
			{ TEXT("Percent"), TEXT("%"), Product }, { TEXT("EqualEqual"), TEXT("=="), Compare }, { TEXT("NotEqual"), TEXT("!="), Compare },
			{ TEXT("Less"), TEXT("<"), Compare }, { TEXT("LessEqual"), TEXT("<="), Compare }, { TEXT("Greater"), TEXT(">"), Compare }, { TEXT("GreaterEqual"), TEXT(">="), Compare } };
		if (Function->GetOuterUClass() == UKismetMathLibrary::StaticClass() && bWired)
		{
			TArray<const UEdGraphPin*> Operands = Inputs;
			Operands.RemoveAll([](const UEdGraphPin* Pin) { return Pin->PinName == TEXT("ErrorTolerance") && Pin->LinkedTo.IsEmpty() && Pin->DoesDefaultValueMatchAutogenerated(); });
			FString Kind;
			Name.Split(TEXT("_"), &Kind, nullptr);
			const FOperator* Operator = Algo::FindByPredicate(Operators, [&Kind](const FOperator& Entry) { return Kind == Entry.Function; });
			if (Name == TEXT("BooleanAND") || Name == TEXT("BooleanOR"))
			{
				bWritten = Operands.Num() > 1 && WriteOperator(Name == TEXT("BooleanAND") ? TEXT("and") : TEXT("or"), Name == TEXT("BooleanAND") ? And : Or, Level, Operands, Text, Used);
			}
			else if (Name == TEXT("Not_PreBool"))
			{
				Text = TEXT("not ");
				bWritten = WriteInput(Inputs[0], Unary, Text, Used);
				if (Level > Unary)
				{
					Text = TEXT("(") + Text + TEXT(")");
				}
			}
			else if (Operator && (Operands.Num() == 2 || (Operands.Num() > 2 && Operator->Own != Compare)))
			{
				bWritten = WriteOperator(Operator->Symbol, Operator->Own, Level, Operands, Text, Used);
			}
		}
		else if (Function->GetOuterUClass() == UKismetStringLibrary::StaticClass() && Name == TEXT("Concat_StrStr") && bWired)
		{
			bWritten = WriteOperator(TEXT("+"), Sum, Level, Inputs, Text, Used);
		}
		if (!bWritten && Function->HasMetaData(TEXT("NativeBreakFunc")))
		{
			Text.Reset();
			Used.Reset();
			bWritten = Inputs.Num() == 1 && WriteMember(Inputs[0], Output->PinName.ToString());
		}
		else if (!bWritten && bMainOutput)
		{
			Text.Reset();
			Used.Reset();
			bWritten = WriteCall(Call, Function, Inputs, Text, Used);
		}
	}
	if (!bWritten)
	{
		return false;
	}
	Out += Text;
	OutNodes.Append(Used);
	OutNodes.Add(Node);
	return true;
}
