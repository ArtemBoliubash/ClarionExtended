// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonScriptBlocks.h"

#include "ClaireonBlueprintHelpers.h"
#include "ClaireonNameResolver.h"
#include "Tools/ClaireonGraphExpression.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_Event.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/UnrealType.h"

FClaireonScriptBlocks::FClaireonScriptBlocks(const UBlueprint* InBlueprint, const UEdGraph* InGraph,
	TArray<TSharedPtr<FJsonValue>>& InNodes, TArray<TSharedPtr<FJsonValue>>& InDefaults, TArray<TSharedPtr<FJsonValue>>& InConnections)
	: Blueprint(InBlueprint)
	, Graph(InGraph)
	, Nodes(InNodes)
	, Defaults(InDefaults)
	, Connections(InConnections)
{
}

bool FClaireonScriptBlocks::Fail(const FString& Message)
{
	if (Error.IsEmpty())
	{
		Error = Message;
		ErrorLine = CurrentLine;
	}
	return false;
}

// ============================================================================
// Tokens
// ============================================================================

bool FClaireonScriptBlocks::Lex(const FString& Text, TArray<FToken>& OutTokens, FString& OutError)
{
	OutTokens.Reset();
	const auto IsWordChar = [](TCHAR C) { return FChar::IsAlnum(C) || C == TEXT('_'); };
	int32 I = 0;
	bool bSpace = false;
	while (I < Text.Len())
	{
		const TCHAR C = Text[I];
		if (FChar::IsWhitespace(C))
		{
			bSpace = true;
			++I;
			continue;
		}
		FToken Token;
		Token.bSpaceBefore = bSpace;
		bSpace = false;
		const int32 Start = I;
		if (C == TEXT('"'))
		{
			++I;
			while (I < Text.Len() && Text[I] != TEXT('"'))
			{
				I += Text[I] == TEXT('\\') ? 2 : 1;
			}
			if (I >= Text.Len())
			{
				OutError = TEXT("a quoted text has no closing quote");
				return false;
			}
			++I;
			Token.Kind = EToken::String;
			Token.Text = Text.Mid(Start + 1, I - Start - 2).ReplaceEscapedCharWithChar();
		}
		else if (IsWordChar(C))
		{
			while (I < Text.Len() && (IsWordChar(Text[I]) || (Text[I] == TEXT(':') && I + 2 < Text.Len() && Text[I + 1] == TEXT(':') && IsWordChar(Text[I + 2]))))
			{
				I += Text[I] == TEXT(':') ? 2 : 1;
			}
			Token.Text = Text.Mid(Start, I - Start);
			// 0.5 is one number, 5A12BC34.then is a node and its pin
			const bool bDigits = Token.Text.Len() == FCString::Strspn(*Token.Text, TEXT("0123456789"));
			if (bDigits && I + 1 < Text.Len() && Text[I] == TEXT('.') && FChar::IsDigit(Text[I + 1]))
			{
				++I;
				while (I < Text.Len() && FChar::IsDigit(Text[I]))
				{
					++I;
				}
				Token.Text = Text.Mid(Start, I - Start);
			}
			Token.Kind = bDigits ? EToken::Number : EToken::Name;
		}
		else
		{
			Token.Kind = EToken::Symbol;
			const FString Pair = Text.Mid(I, 2);
			const bool bPair = Pair == TEXT("&&") || Pair == TEXT("||") || Pair == TEXT("==") || Pair == TEXT("!=")
				|| Pair == TEXT("<=") || Pair == TEXT(">=") || Pair == TEXT("+=") || Pair == TEXT("-=");
			Token.Text = bPair ? Pair : FString::Chr(C);
			I += Token.Text.Len();
			if (!bPair && !FCString::Strchr(TEXT("()+-*/%<>=!,.:"), C))
			{
				OutError = FString::Printf(TEXT("'%c' has no meaning here, quote it if it is part of a text"), C);
				return false;
			}
		}
		OutTokens.Add(Token);
	}
	return true;
}

bool FClaireonScriptBlocks::AtEnd() const
{
	return At >= Tokens.Num();
}

bool FClaireonScriptBlocks::IsSymbol(const TCHAR* Text) const
{
	return !AtEnd() && Tokens[At].Kind == EToken::Symbol && Tokens[At].Text == Text;
}

bool FClaireonScriptBlocks::TakeSymbol(const TCHAR* Text)
{
	if (!IsSymbol(Text))
	{
		return false;
	}
	++At;
	return true;
}

bool FClaireonScriptBlocks::TakeWord(const TCHAR* Text)
{
	if (AtEnd() || Tokens[At].Kind != EToken::Name || Tokens[At].Text != Text)
	{
		return false;
	}
	++At;
	return true;
}

bool FClaireonScriptBlocks::Expect(const TCHAR* Text)
{
	return TakeSymbol(Text) || Fail(FString::Printf(TEXT("expected '%s' before '%s'"), Text, AtEnd() ? TEXT("the end of the line") : *Tokens[At].Text));
}

// ============================================================================
// Names
// ============================================================================

bool FClaireonScriptBlocks::IsNodeRef(const FString& Name) const
{
	return NodeIds.Contains(Name) || FindGraphNode(Name);
}

const UEdGraphNode* FClaireonScriptBlocks::FindGraphNode(const FString& Id) const
{
	if (Id.Len() < 8 || Id.Len() != FCString::Strspn(*Id, TEXT("0123456789ABCDEFabcdef")) || !Graph)
	{
		return nullptr;
	}
	const TObjectPtr<UEdGraphNode>* Found = Graph->Nodes.FindByPredicate([&Id](const UEdGraphNode* Node)
	{
		return Node && Node->NodeGuid.ToString(EGuidFormats::Digits).StartsWith(Id, ESearchCase::IgnoreCase);
	});
	return Found ? Found->Get() : nullptr;
}

bool FClaireonScriptBlocks::IsUnchanged(const FString& Text, const FString& Node, const FString& Pin) const
{
	const UEdGraphNode* Target = FindGraphNode(Node);
	TArray<UEdGraphNode*> Ignored;
	const FString Current = FClaireonGraphExpression::OfPin(Target ? Target->FindPin(Pin, EGPD_Input) : nullptr, Ignored);
	return !Current.IsEmpty() && Current == Text.TrimStartAndEnd();
}

const FProperty* FClaireonScriptBlocks::FindProperty(const FString& Name) const
{
	if (!Blueprint || !Blueprint->SkeletonGeneratedClass)
	{
		return nullptr;
	}
	// Parameters and local variables of the edited function hide the members
	if (Graph)
	{
		if (const UFunction* Function = Blueprint->SkeletonGeneratedClass->FindFunctionByName(Graph->GetFName()))
		{
			if (const FProperty* Local = FindFProperty<FProperty>(Function, FName(*Name)))
			{
				return Local;
			}
		}
	}
	return FindFProperty<FProperty>(Blueprint->SkeletonGeneratedClass, FName(*Name));
}

UClass* FClaireonScriptBlocks::ClassOf(const FProperty* Property)
{
	const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Property);
	return Object ? Object->PropertyClass.Get() : nullptr;
}

const UFunction* FClaireonScriptBlocks::FindFunction(const FString& ClassName, const FString& Name) const
{
	if (ClassName.IsEmpty())
	{
		return ClaireonBlueprintHelpers::FindBareFunction(Blueprint, Name);
	}
	ClaireonNameResolver::FNameResolveResult Result;
	const UClass* Class = ClaireonNameResolver::ResolveClassName(ClassName, nullptr, Result);
	if (!Class)
	{
		return nullptr;
	}
	const UFunction* Function = Class->FindFunctionByName(FName(*Name));
	return Function ? Function : Class->FindFunctionByName(FName(*(TEXT("K2_") + Name)));
}

// ============================================================================
// Entries
// ============================================================================

FString FClaireonScriptBlocks::AddNode(const TSharedRef<FJsonObject>& Spec)
{
	const FString Id = FString::Printf(TEXT("_%d"), NextId++);
	Spec->SetStringField(TEXT("id"), Id);
	Spec->SetNumberField(TEXT("script_line"), CurrentLine);
	Nodes.Add(MakeShared<FJsonValueObject>(Spec));
	return Id;
}

void FClaireonScriptBlocks::AddLink(const FString& From, const FString& FromPin, const FString& To, const FString& ToPin)
{
	const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
	Entry->SetStringField(TEXT("from"), From);
	Entry->SetStringField(TEXT("from_pin"), FromPin);
	Entry->SetStringField(TEXT("to"), To);
	Entry->SetStringField(TEXT("to_pin"), ToPin);
	Entry->SetNumberField(TEXT("script_line"), CurrentLine);
	Connections.Add(MakeShared<FJsonValueObject>(Entry));
}

void FClaireonScriptBlocks::Rename(const FString& From, const FString& To)
{
	const auto Replace = [&From, &To](TArray<TSharedPtr<FJsonValue>>& Entries, const TCHAR* Field)
	{
		for (const TSharedPtr<FJsonValue>& Value : Entries)
		{
			FString Id;
			if (Value->AsObject()->TryGetStringField(Field, Id) && Id == From)
			{
				Value->AsObject()->SetStringField(Field, To);
			}
		}
	};
	Replace(Nodes, TEXT("id"));
	Replace(Defaults, TEXT("node"));
	Replace(Connections, TEXT("from"));
	Replace(Connections, TEXT("to"));
	for (FExecEnd& End : Flow)
	{
		End.Node = End.Node == From ? To : End.Node;
	}
}

bool FClaireonScriptBlocks::Feed(const FValue& Value, const FString& Node, const FString& Pin, const FProperty* Type)
{
	if (Value.Kind == FValue::EKind::Pin)
	{
		AddLink(Value.Node, Value.Pin, Node, Pin);
		return true;
	}

	FString Literal = Value.Text;
	const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Type);
	const FByteProperty* ByteProperty = CastField<FByteProperty>(Type);
	const UEnum* Enum = EnumProperty ? EnumProperty->GetEnum() : ByteProperty ? ByteProperty->Enum.Get() : nullptr;
	// A variable of the enum type wins over an enum value of the same name
	if (Enum && !(Value.Kind == FValue::EKind::Name && FindProperty(Value.Text)))
	{
		// The pin wants the internal name, user enums show another one
		Literal.Split(TEXT("::"), nullptr, &Literal, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		for (int32 Index = 0; Index < Enum->NumEnums(); ++Index)
		{
			const FString Name = Enum->GetNameStringByIndex(Index);
			if (Name.Equals(Literal, ESearchCase::IgnoreCase) || Enum->GetDisplayNameTextByIndex(Index).ToString().Equals(Literal, ESearchCase::IgnoreCase))
			{
				Literal = Name;
				break;
			}
		}
	}
	else if (Value.Kind == FValue::EKind::Name)
	{
		int32 Colons = INDEX_NONE;
		if (Value.Text.FindLastChar(TEXT(':'), Colons))
		{
			Literal = Value.Text.Mid(Colons + 1);
		}
		else
		{
			const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
			Spec->SetStringField(TEXT("node_type"), TEXT("VariableGet"));
			Spec->SetStringField(TEXT("variable_name"), Value.Text);
			AddLink(AddNode(Spec), TEXT("#out"), Node, Pin);
			return true;
		}
	}
	if (Literal == TEXT("None") && ClassOf(Type))
	{
		return true;
	}

	const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
	Entry->SetStringField(TEXT("node"), Node);
	Entry->SetStringField(TEXT("pin"), Pin);
	Entry->SetStringField(TEXT("value"), Literal);
	Entry->SetNumberField(TEXT("script_line"), CurrentLine);
	Defaults.Add(MakeShared<FJsonValueObject>(Entry));
	return true;
}

bool FClaireonScriptBlocks::AddExec(const FString& Node, const TCHAR* InPin, const TCHAR* OutPin)
{
	if (!bInBlock)
	{
		return true;
	}
	if (Flow.IsEmpty())
	{
		return Fail(TEXT("nothing runs this line, the chain ended before it"));
	}
	for (const FExecEnd& End : Flow)
	{
		AddLink(End.Node, End.Pin, Node, InPin);
	}
	Flow = { { Node, OutPin } };
	return true;
}

// ============================================================================
// Expressions
// ============================================================================

bool FClaireonScriptBlocks::ParseOr(FValue& Out)
{
	return ParseLogic(Out, TEXT("or"), TEXT("||"), TEXT("KismetMathLibrary.BooleanOR"), &FClaireonScriptBlocks::ParseAnd);
}

bool FClaireonScriptBlocks::ParseAnd(FValue& Out)
{
	return ParseLogic(Out, TEXT("and"), TEXT("&&"), TEXT("KismetMathLibrary.BooleanAND"), &FClaireonScriptBlocks::ParseCompare);
}

bool FClaireonScriptBlocks::ParseLogic(FValue& Out, const TCHAR* Word, const TCHAR* Symbol, const TCHAR* Function, bool (FClaireonScriptBlocks::*Next)(FValue&))
{
	TArray<FValue> Values;
	do
	{
		if (!(this->*Next)(Values.AddDefaulted_GetRef()))
		{
			return false;
		}
	}
	while (TakeSymbol(Symbol) || TakeWord(Word));
	if (Values.Num() == 1)
	{
		Out = Values[0];
		return true;
	}
	// One node takes the whole row, a pin for each value
	const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
	Spec->SetStringField(TEXT("node_type"), TEXT("CallFunction"));
	Spec->SetStringField(TEXT("function_name"), Function);
	Spec->SetNumberField(TEXT("num_extra_pins"), Values.Num() - 2);
	Out = FValue();
	Out.Kind = FValue::EKind::Pin;
	Out.Node = AddNode(Spec);
	Out.Pin = TEXT("ReturnValue");
	for (int32 Index = 0; Index < Values.Num(); ++Index)
	{
		if (!Feed(Values[Index], Out.Node, FString::Printf(TEXT("#%d"), Index), nullptr))
		{
			return false;
		}
	}
	return true;
}

bool FClaireonScriptBlocks::ParseCompare(FValue& Out)
{
	if (!ParseSum(Out))
	{
		return false;
	}
	for (const TCHAR* Symbol : { TEXT("=="), TEXT("!="), TEXT("<="), TEXT(">="), TEXT("<"), TEXT(">") })
	{
		if (TakeSymbol(Symbol))
		{
			const FValue Left = Out;
			FValue Right;
			return ParseSum(Right) && MakeOperator(Symbol, Left, Right, Out);
		}
	}
	return true;
}

bool FClaireonScriptBlocks::ParseSum(FValue& Out)
{
	if (!ParseProduct(Out))
	{
		return false;
	}
	while (IsSymbol(TEXT("+")) || IsSymbol(TEXT("-")))
	{
		const FString Symbol = Tokens[At++].Text;
		const FValue Left = Out;
		FValue Right;
		if (!ParseProduct(Right) || !MakeOperator(Symbol, Left, Right, Out))
		{
			return false;
		}
	}
	return true;
}

bool FClaireonScriptBlocks::ParseProduct(FValue& Out)
{
	if (!ParseUnary(Out))
	{
		return false;
	}
	while (IsSymbol(TEXT("*")) || IsSymbol(TEXT("/")) || IsSymbol(TEXT("%")))
	{
		const FString Symbol = Tokens[At++].Text;
		const FValue Left = Out;
		FValue Right;
		if (!ParseUnary(Right) || !MakeOperator(Symbol, Left, Right, Out))
		{
			return false;
		}
	}
	return true;
}

bool FClaireonScriptBlocks::ParseUnary(FValue& Out)
{
	if (TakeSymbol(TEXT("!")) || TakeWord(TEXT("not")))
	{
		FValue Value;
		if (!ParseUnary(Value))
		{
			return false;
		}
		const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
		Spec->SetStringField(TEXT("node_type"), TEXT("CallFunction"));
		Spec->SetStringField(TEXT("function_name"), TEXT("KismetMathLibrary.Not_PreBool"));
		Out = FValue();
		Out.Kind = FValue::EKind::Pin;
		Out.Node = AddNode(Spec);
		Out.Pin = TEXT("ReturnValue");
		return Feed(Value, Out.Node, TEXT("A"), nullptr);
	}
	if (TakeSymbol(TEXT("-")))
	{
		if (!ParseUnary(Out))
		{
			return false;
		}
		if (Out.Kind == FValue::EKind::Literal)
		{
			Out.Text = TEXT("-") + Out.Text;
			return true;
		}
		FValue MinusOne;
		MinusOne.Text = TEXT("-1");
		const FValue Value = Out;
		return MakeOperator(TEXT("*"), Value, MinusOne, Out);
	}
	return ParsePostfix(Out);
}

bool FClaireonScriptBlocks::MakeOperator(const FString& Symbol, const FValue& A, const FValue& B, FValue& Out)
{
	const auto TypeOf = [this](const FValue& Value)
	{
		return Value.Kind == FValue::EKind::Name && !Value.Type ? FindProperty(Value.Text) : Value.Type;
	};
	const FProperty* Type = TypeOf(A) ? TypeOf(A) : TypeOf(B);
	const FByteProperty* Byte = CastField<FByteProperty>(Type);
	const bool bEquality = Symbol == TEXT("==") || Symbol == TEXT("!=");

	const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
	Out = FValue();
	Out.Kind = FValue::EKind::Pin;
	Out.Pin = TEXT("#out");
	if (bEquality && (CastField<FEnumProperty>(Type) || (Byte && Byte->Enum)))
	{
		Spec->SetStringField(TEXT("node_type"), TEXT("Generic"));
		Spec->SetStringField(TEXT("class_name"), Symbol == TEXT("==") ? TEXT("K2Node_EnumEquality") : TEXT("K2Node_EnumInequality"));
		Out.Node = AddNode(Spec);
		return Feed(A, Out.Node, TEXT("A"), Type) && Feed(B, Out.Node, TEXT("B"), Type);
	}

	Spec->SetStringField(TEXT("node_type"), TEXT("CallFunction"));
	const bool bText = CastField<FStrProperty>(Type) != nullptr;
	if (Symbol == TEXT("+") && bText)
	{
		Spec->SetStringField(TEXT("function_name"), TEXT("KismetStringLibrary.Concat_StrStr"));
	}
	else if (Symbol == TEXT("%"))
	{
		Spec->SetStringField(TEXT("function_name"), CastField<FIntProperty>(Type) ? TEXT("KismetMathLibrary.Percent_IntInt") : TEXT("KismetMathLibrary.Percent_FloatFloat"));
	}
	else if (bEquality && ClassOf(Type))
	{
		Spec->SetStringField(TEXT("function_name"), Symbol == TEXT("==") ? TEXT("KismetMathLibrary.EqualEqual_ObjectObject") : TEXT("KismetMathLibrary.NotEqual_ObjectObject"));
	}
	else
	{
		const TMap<FString, const TCHAR*> Names = {
			{ TEXT("+"), TEXT("Add") }, { TEXT("-"), TEXT("Subtract") }, { TEXT("*"), TEXT("Multiply") }, { TEXT("/"), TEXT("Divide") },
			{ TEXT("=="), TEXT("EqualEqual") }, { TEXT("!="), TEXT("NotEqual") }, { TEXT("<"), TEXT("Less") }, { TEXT("<="), TEXT("LessEqual") },
			{ TEXT(">"), TEXT("Greater") }, { TEXT(">="), TEXT("GreaterEqual") } };
		// The operator node takes the types of its wires, so one spelling covers floats, ints and vectors
		Spec->SetStringField(TEXT("function_name"), FString::Printf(TEXT("KismetMathLibrary.%s_DoubleDouble"), Names.FindChecked(Symbol)));
		Spec->SetStringField(TEXT("node_class"), TEXT("K2Node_PromotableOperator"));
		const bool bArithmetic = !bEquality && Symbol[0] != TEXT('<') && Symbol[0] != TEXT('>');
		Out.Type = bArithmetic ? Type : nullptr;
	}
	Out.Node = AddNode(Spec);
	return Feed(A, Out.Node, TEXT("A"), Type) && Feed(B, Out.Node, TEXT("B"), Type);
}

bool FClaireonScriptBlocks::ParseCast(FValue& Out)
{
	// Cast(Class, value)
	if (AtEnd() || Tokens[At].Kind == EToken::Symbol)
	{
		return Fail(TEXT("expected Cast(Class, value)"));
	}
	const FString ClassName = Tokens[At++].Text;
	FValue Value;
	if (!Expect(TEXT(",")) || !ParseOr(Value) || !Expect(TEXT(")")))
	{
		return false;
	}
	ClaireonNameResolver::FNameResolveResult Result;
	const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
	Spec->SetStringField(TEXT("node_type"), TEXT("Cast"));
	Spec->SetStringField(TEXT("target_class"), ClassName);
	Out = FValue();
	Out.Kind = FValue::EKind::Pin;
	Out.Class = ClaireonNameResolver::ResolveClassName(ClassName, nullptr, Result);
	Out.Node = AddNode(Spec);
	Out.Pin = TEXT("#out");
	return Feed(Value, Out.Node, TEXT("Object"), nullptr) && AddExec(Out.Node);
}

bool FClaireonScriptBlocks::ParseCall(const UFunction* Function, const FString& Name, const FValue* Target, FValue& Out)
{
	// The opening bracket is taken
	TArray<const FProperty*> Inputs;
	if (Function)
	{
		const FString WorldContext = Function->GetMetaData(TEXT("WorldContext"));
		const FString Latent = Function->GetMetaData(TEXT("LatentInfo"));
		for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
		{
			const bool bOutput = It->HasAnyPropertyFlags(CPF_ReturnParm) || (It->HasAnyPropertyFlags(CPF_OutParm) && !It->HasAnyPropertyFlags(CPF_ReferenceParm));
			if (!bOutput && It->GetName() != WorldContext && It->GetName() != Latent)
			{
				Inputs.Add(*It);
			}
		}
	}

	struct FArgument
	{
		FString Pin;
		const FProperty* Type = nullptr;
		FValue Value;
	};
	TArray<FArgument> Arguments;
	int32 Position = 0;
	while (!TakeSymbol(TEXT(")")))
	{
		if (!Arguments.IsEmpty() && !Expect(TEXT(",")))
		{
			return false;
		}
		FArgument& Argument = Arguments.AddDefaulted_GetRef();
		const bool bNamed = At + 1 < Tokens.Num() && (Tokens[At].Kind == EToken::Name || Tokens[At].Kind == EToken::String)
			&& Tokens[At + 1].Kind == EToken::Symbol && Tokens[At + 1].Text == TEXT("=");
		if (bNamed)
		{
			Argument.Pin = Tokens[At].Text;
			At += 2;
			const FProperty* const* Found = Inputs.FindByPredicate([&Argument](const FProperty* Input) { return Input->GetName().Equals(Argument.Pin, ESearchCase::IgnoreCase); });
			Argument.Type = Found ? *Found : nullptr;
		}
		else
		{
			if (Function && !Inputs.IsValidIndex(Position))
			{
				return Fail(FString::Printf(TEXT("%s takes %d argument(s)"), *Name, Inputs.Num()));
			}
			Argument.Pin = Function ? Inputs[Position]->GetName() : FString::Printf(TEXT("#%d"), Position);
			Argument.Type = Function ? Inputs[Position] : nullptr;
			++Position;
		}
		if (!ParseOr(Argument.Value))
		{
			return false;
		}
	}

	const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
	bool bPure = false;
	if (Function)
	{
		UClass* Owner = Function->GetOuterUClass();
		const bool bSelf = !Target && Blueprint && Blueprint->SkeletonGeneratedClass && Blueprint->SkeletonGeneratedClass->IsChildOf(Owner);
		Spec->SetStringField(TEXT("node_type"), TEXT("CallFunction"));
		Spec->SetStringField(TEXT("function_name"), Function->GetName());
		if (!bSelf)
		{
			Spec->SetStringField(TEXT("function_class"), Owner->GetAuthoritativeClass()->GetPathName());
		}
		bPure = Function->HasAnyFunctionFlags(FUNC_BlueprintPure);
		Out.Type = Function->GetReturnProperty();
		Out.Class = ClassOf(Out.Type);
	}
	else
	{
		Spec->SetStringField(TEXT("node_type"), Name);
	}
	Out.Kind = FValue::EKind::Pin;
	Out.Node = AddNode(Spec);
	Out.Pin = TEXT("#out");
	if (Target && !Feed(*Target, Out.Node, TEXT("self"), nullptr))
	{
		return false;
	}
	for (const FArgument& Argument : Arguments)
	{
		if (!Feed(Argument.Value, Out.Node, Argument.Pin, Argument.Type))
		{
			return false;
		}
	}
	return bPure || AddExec(Out.Node);
}

bool FClaireonScriptBlocks::ReadMember(const FValue& Base, const FString& Name, FValue& Out)
{
	const FProperty* BaseType = Base.Kind == FValue::EKind::Name ? FindProperty(Base.Text) : Base.Type;
	UClass* Class = Base.Class ? Base.Class : ClassOf(BaseType);
	const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
	Out = FValue();
	Out.Kind = FValue::EKind::Pin;
	if (Class)
	{
		const FProperty* Member = FindFProperty<FProperty>(Class, FName(*Name));
		if (!Member)
		{
			return Fail(FString::Printf(TEXT("%s has no variable '%s'"), *Class->GetName(), *Name));
		}
		Spec->SetStringField(TEXT("node_type"), TEXT("VariableGet"));
		Spec->SetStringField(TEXT("variable_name"), Name);
		Spec->SetStringField(TEXT("member_parent"), Class->GetPathName());
		Out.Type = Member;
		Out.Class = ClassOf(Member);
		Out.Node = AddNode(Spec);
		Out.Pin = Name;
		return Feed(Base, Out.Node, TEXT("self"), nullptr);
	}
	const FStructProperty* StructProperty = CastField<FStructProperty>(BaseType);
	if (const UScriptStruct* Struct = StructProperty ? StructProperty->Struct.Get() : Base.Struct)
	{
		// Vectors, hit results and the like name their own break function
		if (const UFunction* Break = FindObject<UFunction>(nullptr, *Struct->GetMetaData(TEXT("HasNativeBreak"))))
		{
			Spec->SetStringField(TEXT("node_type"), TEXT("CallFunction"));
			Spec->SetStringField(TEXT("function_name"), Break->GetName());
			Spec->SetStringField(TEXT("function_class"), Break->GetOuterUClass()->GetPathName());
		}
		else
		{
			Spec->SetStringField(TEXT("node_type"), TEXT("BreakStruct"));
			Spec->SetStringField(TEXT("struct_type"), Struct->GetPathName());
		}
		Out.Type = FindFProperty<FProperty>(Struct, FName(*Name));
		Out.Class = ClassOf(Out.Type);
		Out.Node = AddNode(Spec);
		Out.Pin = Name;
		return Feed(Base, Out.Node, TEXT("#0"), nullptr);
	}
	return Fail(FString::Printf(TEXT("the type of '%s' is not known here, write Class.Function(self=%s) or read the pin of a node"),
		Base.Kind == FValue::EKind::Name ? *Base.Text : *Base.Node, Base.Kind == FValue::EKind::Name ? *Base.Text : TEXT("value")));
}

bool FClaireonScriptBlocks::ParsePostfix(FValue& Out)
{
	if (AtEnd())
	{
		return Fail(TEXT("a value is missing at the end of the line"));
	}
	const FToken Token = Tokens[At++];
	Out = FValue();
	if (Token.Kind == EToken::Symbol)
	{
		if (Token.Text != TEXT("("))
		{
			return Fail(FString::Printf(TEXT("a value is missing before '%s'"), *Token.Text));
		}
		if (!ParseOr(Out) || !Expect(TEXT(")")))
		{
			return false;
		}
	}
	else if (Token.Kind == EToken::String)
	{
		Out.Text = Token.Text;
		Out.Type = CastField<FStrProperty>(FStrProperty::StaticClass()->GetDefaultObject());
		return true;
	}
	else if (const FValue* Known = Scope.Find(Token.Text))
	{
		Out = *Known;
		// A name bound to a node also gives the other pins of that node
		if (Known->Kind == FValue::EKind::Pin && IsSymbol(TEXT(".")) && At + 1 < Tokens.Num() && Tokens[At + 1].Kind != EToken::Symbol)
		{
			const FString Member = Tokens[At + 1].Text;
			const bool bCall = At + 2 < Tokens.Num() && Tokens[At + 2].Text == TEXT("(");
			UClass* Class = Known->Class ? Known->Class : ClassOf(Known->Type);
			const bool bOnValue = (Class && FindFProperty<FProperty>(Class, FName(*Member))) || CastField<FStructProperty>(Known->Type);
			if (!bCall && !bOnValue)
			{
				At += 2;
				Out = FValue();
				Out.Kind = FValue::EKind::Pin;
				Out.Node = Known->Node;
				Out.Pin = Member;
			}
		}
	}
	else if (!IsSymbol(TEXT("(")) && IsNodeRef(Token.Text))
	{
		Out.Kind = FValue::EKind::Pin;
		Out.Node = Token.Text;
		Out.Pin = TEXT("#out");
		if (TakeSymbol(TEXT(".")))
		{
			if (AtEnd() || Tokens[At].Kind == EToken::Symbol)
			{
				return Fail(FString::Printf(TEXT("a pin name is missing after '%s.'"), *Token.Text));
			}
			Out.Pin = Tokens[At++].Text;
		}
		const UEdGraphNode* Source = NodeIds.Contains(Token.Text) ? nullptr : FindGraphNode(Token.Text);
		if (const UEdGraphPin* Pin = Source ? Source->FindPin(Out.Pin, EGPD_Output) : nullptr)
		{
			Out.Class = Cast<UClass>(Pin->PinType.PinSubCategoryObject.Get());
			Out.Struct = Cast<UScriptStruct>(Pin->PinType.PinSubCategoryObject.Get());
		}
	}
	else if (Token.Kind == EToken::Number)
	{
		Out.Text = Token.Text;
		return true;
	}
	else if (Token.Text == TEXT("true") || Token.Text == TEXT("false") || Token.Text == TEXT("None"))
	{
		Out.Text = Token.Text;
		return true;
	}
	else if (TakeSymbol(TEXT("(")))
	{
		if (Token.Text == TEXT("Cast"))
		{
			if (!ParseCast(Out))
			{
				return false;
			}
		}
		else if (Token.Text == TEXT("access"))
		{
			// access(Movement.Speed) is a Property Access node
			FString Path;
			while (!AtEnd() && !IsSymbol(TEXT(")")))
			{
				Path += Tokens[At++].Text;
			}
			if (!Expect(TEXT(")")))
			{
				return false;
			}
			const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
			Spec->SetStringField(TEXT("node_type"), TEXT("Generic"));
			Spec->SetStringField(TEXT("class_name"), TEXT("K2Node_PropertyAccess"));
			Out.Kind = FValue::EKind::Pin;
			Out.Node = AddNode(Spec);
			Out.Pin = TEXT("#out");
			const TSharedRef<FJsonObject> Default = MakeShared<FJsonObject>();
			Default->SetStringField(TEXT("node"), Out.Node);
			Default->SetStringField(TEXT("pin"), TEXT("Path"));
			Default->SetStringField(TEXT("value"), Path);
			Defaults.Add(MakeShared<FJsonValueObject>(Default));
		}
		else if (!ParseCall(FindFunction(FString(), Token.Text), Token.Text, nullptr, Out))
		{
			return false;
		}
	}
	else if (At + 2 < Tokens.Num() && IsSymbol(TEXT(".")) && Tokens[At + 2].Text == TEXT("(")
		&& Token.Text != TEXT("self") && !FindProperty(Token.Text))
	{
		// Class.Function(...)
		const FString Name = Tokens[At + 1].Text;
		At += 3;
		const UFunction* Function = FindFunction(Token.Text, Name);
		if (!Function)
		{
			return Fail(FString::Printf(TEXT("function '%s' not found on '%s'"), *Name, *Token.Text));
		}
		if (!ParseCall(Function, Name, nullptr, Out))
		{
			return false;
		}
	}
	else if (Token.Text == TEXT("self"))
	{
		if (At + 2 < Tokens.Num() && IsSymbol(TEXT(".")) && Tokens[At + 2].Text == TEXT("("))
		{
			const FString Name = Tokens[At + 1].Text;
			At += 3;
			if (!ParseCall(FindFunction(FString(), Name), Name, nullptr, Out))
			{
				return false;
			}
		}
		else
		{
			const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
			Spec->SetStringField(TEXT("node_type"), TEXT("Generic"));
			Spec->SetStringField(TEXT("class_name"), TEXT("K2Node_Self"));
			Out.Kind = FValue::EKind::Pin;
			Out.Class = Blueprint ? Blueprint->SkeletonGeneratedClass : nullptr;
			Out.Node = AddNode(Spec);
			Out.Pin = TEXT("#out");
		}
	}
	else
	{
		Out.Kind = FValue::EKind::Name;
		Out.Text = Token.Text;
		Out.Type = FindProperty(Token.Text);
	}

	while (TakeSymbol(TEXT(".")))
	{
		if (AtEnd() || Tokens[At].Kind == EToken::Symbol)
		{
			return Fail(TEXT("a name is missing after '.'"));
		}
		const FString Name = Tokens[At++].Text;
		const FValue Base = Out;
		if (!TakeSymbol(TEXT("(")))
		{
			if (!ReadMember(Base, Name, Out))
			{
				return false;
			}
			continue;
		}
		UClass* Class = Base.Class ? Base.Class : ClassOf(Base.Type);
		if (!Class)
		{
			return Fail(FString::Printf(TEXT("the class of the object before '.%s(' is not known here, write Class.%s(self=...)"), *Name, *Name));
		}
		const UFunction* Function = FindFunction(Class->GetPathName(), Name);
		if (!Function)
		{
			return Fail(FString::Printf(TEXT("function '%s' not found on '%s'"), *Name, *Class->GetName()));
		}
		Out = FValue();
		if (!ParseCall(Function, Name, &Base, Out))
		{
			return false;
		}
	}
	return true;
}

bool FClaireonScriptBlocks::IsExpression(const FString& Text) const
{
	TArray<FToken> Parts;
	FString Ignored;
	if (!Lex(Text, Parts, Ignored) || Parts.IsEmpty())
	{
		return false;
	}
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		const FToken& Part = Parts[Index];
		const bool bWordOperator = Part.Kind == EToken::Name && Index > 0 && Index + 1 < Parts.Num() && (Part.Text == TEXT("and") || Part.Text == TEXT("or"));
		const bool bSpaced = Part.bSpaceBefore && Index + 1 < Parts.Num() && Parts[Index + 1].bSpaceBefore;
		if ((Part.Text == TEXT("(") && (Index == 0 || !Part.bSpaceBefore || Parts[Index - 1].Kind == EToken::Symbol)) || (Index == 0 && (Part.Text == TEXT("!") || Part.Text == TEXT("-") || Part.Text == TEXT("not"))) || bWordOperator
			|| (Part.Kind == EToken::Symbol && bSpaced && Part.Text != TEXT(",") && Part.Text != TEXT(".") && Part.Text != TEXT(":")))
		{
			return true;
		}
	}
	// Name.Member.Member, a node id with one name after it is a plain pin
	for (int32 Index = 1; Index < Parts.Num(); Index += 2)
	{
		if (Parts[Index].Text != TEXT(".") || Parts[Index].bSpaceBefore || Index + 1 == Parts.Num())
		{
			return false;
		}
	}
	const FString& First = Parts[0].Text;
	if (IsNodeRef(First))
	{
		return Parts.Num() > 3;
	}
	return Parts[0].Kind == EToken::Name && (First == TEXT("self") || FindProperty(First));
}

bool FClaireonScriptBlocks::Assign(const FString& Text, const FString& Node, const FString& Pin, int32 LineNumber)
{
	CurrentLine = LineNumber;
	FString LexError;
	if (!Lex(Text, Tokens, LexError))
	{
		return Fail(LexError);
	}
	At = 0;
	FValue Value;
	if (!ParseOr(Value))
	{
		return false;
	}
	if (!AtEnd())
	{
		return Fail(FString::Printf(TEXT("'%s' is not expected here"), *Tokens[At].Text));
	}
	return Feed(Value, Node, Pin, nullptr);
}

// ============================================================================
// Statements
// ============================================================================

bool FClaireonScriptBlocks::IsBlockHeader(const FString& Line)
{
	return Line.EndsWith(TEXT(":")) && (Line.StartsWith(TEXT("event ")) || Line.StartsWith(TEXT("after ")) || Line == TEXT("body:"));
}

bool FClaireonScriptBlocks::LoadLine(int32 Index)
{
	LineIndex = Index;
	CurrentLine = Lines[Index].Number;
	At = 0;
	FString LexError;
	return Lex(Lines[Index].Text, Tokens, LexError) || Fail(LexError);
}

bool FClaireonScriptBlocks::Build(const TArray<FLine>& InLines)
{
	Lines = InLines;
	Scope.Reset();
	LoopStack.Reset();
	Flow.Reset();
	OldNext.Reset();
	bInBlock = true;
	bResultUsed = false;
	bool bDone = LoadLine(0) && Header(Lines[0]);
	if (bDone && Lines.Num() > 1)
	{
		LineIndex = 1;
		bDone = Body(Lines[0].Indent);
	}
	for (int32 End = 0; bDone && End < Flow.Num(); ++End)
	{
		for (const FExecEnd& Next : OldNext)
		{
			AddLink(Flow[End].Node, Flow[End].Pin, Next.Node, Next.Pin);
			// The same script can delete the old nodes
			Connections.Last()->AsObject()->SetBoolField(TEXT("optional"), true);
		}
	}
	bInBlock = false;
	return bDone;
}

bool FClaireonScriptBlocks::Header(const FLine& Line)
{
	if (TakeWord(TEXT("body")))
	{
		Flow = { { TEXT("@entry"), TEXT("then") } };
		return true;
	}
	if (TakeWord(TEXT("after")))
	{
		// The text is a node with an optional pin, titles and pins with spaces are quoted
		if (AtEnd() || Tokens[At].Kind == EToken::Symbol)
		{
			return Fail(TEXT("expected 'after node:' or 'after node.pin:'"));
		}
		FExecEnd End = { Tokens[At++].Text, TEXT("then") };
		if (TakeSymbol(TEXT(".")) && !AtEnd())
		{
			End.Pin = Tokens[At++].Text;
		}
		Flow = { End };
		// What ran next until now, it goes on after the new lines
		const UEdGraphNode* Node = FindGraphNode(End.Node);
		const UEdGraphPin* Pin = Node ? Node->FindPin(End.Pin, EGPD_Output) : nullptr;
		for (const UEdGraphPin* Linked : Pin ? Pin->LinkedTo : TArray<UEdGraphPin*>())
		{
			OldNext.Add({ Linked->GetOwningNode()->NodeGuid.ToString(EGuidFormats::Digits), Linked->PinName.ToString() });
		}
		return Expect(TEXT(":"));
	}

	TakeWord(TEXT("event"));
	if (AtEnd() || Tokens[At].Kind != EToken::Name)
	{
		return Fail(TEXT("expected 'event Name(Param: type, ...):'"));
	}
	FString Name = Tokens[At++].Text;
	const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
	const UFunction* Override = nullptr;
	// An event the graph has already is used as it is
	const UK2Node_Event* Existing = nullptr;
	if (TakeSymbol(TEXT(".")))
	{
		if (AtEnd() || Tokens[At].Kind != EToken::Name)
		{
			return Fail(TEXT("expected 'event Component.Event(Param, ...):'"));
		}
		const FString Delegate = Tokens[At++].Text;
		Spec->SetStringField(TEXT("node_type"), TEXT("ComponentBoundEvent"));
		Spec->SetStringField(TEXT("component_name"), Name);
		Spec->SetStringField(TEXT("delegate_name"), Delegate);
		const FObjectProperty* Component = Blueprint ? FindFProperty<FObjectProperty>(Blueprint->SkeletonGeneratedClass, FName(*Name)) : nullptr;
		const FMulticastDelegateProperty* Property = Component ? FindFProperty<FMulticastDelegateProperty>(Component->PropertyClass, FName(*Delegate)) : nullptr;
		if (!Property)
		{
			return Fail(FString::Printf(TEXT("the Blueprint has no component '%s' with an event '%s'"), *Name, *Delegate));
		}
		Override = Property->SignatureFunction;
		Existing = Cast<UK2Node_Event>(FKismetEditorUtilities::FindBoundEventForComponent(Blueprint, Property->GetFName(), Component->GetFName()));
		Name += TEXT("_") + Delegate;
	}
	else
	{
		Spec->SetStringField(TEXT("node_type"), TEXT("EventOverride"));
		Spec->SetStringField(TEXT("function_name"), Name);
		Override = Blueprint && Blueprint->ParentClass ? Blueprint->ParentClass->FindFunctionByName(FName(*Name)) : nullptr;
		Existing = Override ? FBlueprintEditorUtils::FindOverrideForFunction(Blueprint, Override->GetOuterUClass(), Override->GetFName()) : nullptr;
	}
	// The grey placeholder of a new Blueprint gives way to a real node
	Existing = Existing && Existing->IsAutomaticallyPlacedGhostNode() ? nullptr : Existing;
	const FString NodeRef = Existing ? Existing->NodeGuid.ToString(EGuidFormats::Digits) : Name;
	const UEdGraphPin* Then = Existing ? Existing->FindPin(UEdGraphSchema_K2::PN_Then) : nullptr;
	if (Then && !Then->LinkedTo.IsEmpty())
	{
		return Fail(FString::Printf(TEXT("event %s runs a chain already, write 'after <node>:' to put lines behind a node of it, 'after %s:' for the start"), *Name, *NodeRef.Left(8)));
	}
	TArray<TSharedPtr<FJsonValue>> Pins;
	if (TakeSymbol(TEXT("(")))
	{
		bool bFirst = true;
		while (!TakeSymbol(TEXT(")")))
		{
			if ((!bFirst && !Expect(TEXT(","))) || AtEnd() || Tokens[At].Kind != EToken::Name)
			{
				return Fail(TEXT("expected 'event Name(Param: type, ...):'"));
			}
			bFirst = false;
			FValue Param;
			Param.Kind = FValue::EKind::Pin;
			Param.Node = NodeRef;
			Param.Pin = Tokens[At++].Text;
			Param.Type = Override ? FindFProperty<FProperty>(Override, FName(*Param.Pin)) : nullptr;
			Param.Class = ClassOf(Param.Type);
			if (TakeSymbol(TEXT(":")))
			{
				// Container and template types keep their brackets
				FString Type;
				int32 Depth = 0;
				while (!AtEnd() && (Depth > 0 || (!IsSymbol(TEXT(",")) && !IsSymbol(TEXT(")")))))
				{
					Depth += IsSymbol(TEXT("<")) ? 1 : IsSymbol(TEXT(">")) ? -1 : 0;
					Type += Tokens[At++].Text;
				}
				const TSharedRef<FJsonObject> Pin = MakeShared<FJsonObject>();
				Pin->SetStringField(TEXT("name"), Param.Pin);
				Pin->SetStringField(TEXT("type"), Type);
				Pins.Add(MakeShared<FJsonValueObject>(Pin));
				if (!Param.Class && !Type.IsEmpty() && FChar::IsUpper(Type[0]))
				{
					ClaireonNameResolver::FNameResolveResult Result;
					Param.Class = ClaireonNameResolver::ResolveClassName(Type, nullptr, Result);
				}
			}
			Scope.Add(Param.Pin, Param);
		}
	}
	if (!Override && !Pins.IsEmpty())
	{
		Spec->SetStringField(TEXT("node_type"), TEXT("CustomEvent"));
		Spec->SetStringField(TEXT("event_name"), Name);
		Spec->SetArrayField(TEXT("user_defined_pins"), Pins);
	}
	if (!Existing)
	{
		if (NodeIds.Contains(Name))
		{
			return Fail(FString::Printf(TEXT("the script has a node '%s' already"), *Name));
		}
		Rename(AddNode(Spec), Name);
		NodeIds.Add(Name);
	}
	Flow = { { NodeRef, TEXT("then") } };
	return Expect(TEXT(":"));
}

bool FClaireonScriptBlocks::Body(int32 ParentIndent)
{
	if (LineIndex >= Lines.Num() || Lines[LineIndex].Indent <= ParentIndent)
	{
		return Fail(TEXT("a line that ends with ':' needs indented lines below it"));
	}
	const int32 Indent = Lines[LineIndex].Indent;
	while (LineIndex < Lines.Num() && Lines[LineIndex].Indent >= Indent)
	{
		if (!LoadLine(LineIndex))
		{
			return false;
		}
		if (Lines[LineIndex].Indent > Indent)
		{
			return Fail(TEXT("this line is indented deeper than the block it is in"));
		}
		if (!Statement())
		{
			return false;
		}
	}
	if (LineIndex < Lines.Num() && Lines[LineIndex].Indent > ParentIndent)
	{
		CurrentLine = Lines[LineIndex].Number;
		return Fail(TEXT("the indent of this line matches no block"));
	}
	return true;
}

bool FClaireonScriptBlocks::Statement()
{
	const int32 Indent = Lines[LineIndex].Indent;
	if (TakeWord(TEXT("if")))
	{
		return If(Indent);
	}
	if (TakeWord(TEXT("for")))
	{
		return For();
	}
	if (TakeWord(TEXT("while")))
	{
		return While();
	}
	if (TakeWord(TEXT("return")))
	{
		return Return();
	}
	const auto Finish = [this]()
	{
		++LineIndex;
		return AtEnd() || Fail(FString::Printf(TEXT("'%s' is not expected here"), *Tokens[At].Text));
	};
	if (TakeWord(TEXT("pass")))
	{
		return Finish();
	}
	if (TakeWord(TEXT("break")))
	{
		if (LoopStack.IsEmpty() || LoopStack.Last().IsEmpty())
		{
			return Fail(TEXT("break needs a for loop around it"));
		}
		AddExec(LoopStack.Last(), TEXT("Break"));
		Flow.Reset();
		return Error.IsEmpty() && Finish();
	}
	if (TakeWord(TEXT("let")))
	{
		if (At + 1 >= Tokens.Num() || Tokens[At].Kind != EToken::Name || Tokens[At + 1].Text != TEXT("="))
		{
			return Fail(TEXT("expected 'let name = value'"));
		}
		const FString Name = Tokens[At].Text;
		At += 2;
		FValue Value;
		if (!ParseOr(Value))
		{
			return false;
		}
		// The node behind the value takes the name, later lines of the script can use it as an id
		if (Value.Kind == FValue::EKind::Pin && Value.Node.StartsWith(TEXT("_")) && !NodeIds.Contains(Name))
		{
			Rename(Value.Node, Name);
			Value.Node = Name;
			NodeIds.Add(Name);
		}
		Scope.Add(Name, Value);
		return Finish();
	}

	// Target = value, Target += value
	const int32 Assignment = Tokens.IndexOfByPredicate([](const FToken& Token)
	{
		return Token.Kind == EToken::Symbol && (Token.Text == TEXT("=") || Token.Text == TEXT("+=") || Token.Text == TEXT("-="));
	});
	const int32 Bracket = Tokens.IndexOfByPredicate([](const FToken& Token) { return Token.Kind == EToken::Symbol && Token.Text == TEXT("("); });
	if (Assignment != INDEX_NONE && (Bracket == INDEX_NONE || Bracket > Assignment))
	{
		if (Assignment == 0 || Tokens[Assignment - 1].Kind == EToken::Symbol)
		{
			return Fail(TEXT("expected 'Variable = value'"));
		}
		const FString Symbol = Tokens[Assignment].Text;
		const FString Member = Tokens[Assignment - 1].Text;
		// The part before the last dot is the object or the node that has the member
		FValue Base;
		const bool bMember = Assignment >= 3;
		const bool bNodePin = bMember && Assignment == 3 && !Scope.Contains(Tokens[0].Text) && IsNodeRef(Tokens[0].Text);
		if (bMember && !bNodePin)
		{
			TArray<FToken> Whole = Tokens;
			Tokens.SetNum(Assignment - 2);
			const bool bParsed = ParsePostfix(Base);
			Tokens = MoveTemp(Whole);
			if (!bParsed)
			{
				return false;
			}
		}
		At = Assignment + 1;
		FValue Value;
		if (!ParseOr(Value))
		{
			return false;
		}
		if (bNodePin)
		{
			return Feed(Value, Tokens[0].Text, Member, nullptr) && Finish();
		}
		UClass* Class = Base.Class ? Base.Class : ClassOf(Base.Type);
		if (bMember && !Class)
		{
			return Fail(FString::Printf(TEXT("the class of the object before '.%s' is not known here"), *Member));
		}
		const FProperty* Type = bMember ? FindFProperty<FProperty>(Class, FName(*Member)) : FindProperty(Member);
		if (Symbol != TEXT("="))
		{
			FValue Old;
			Old.Kind = FValue::EKind::Name;
			Old.Text = Member;
			Old.Type = Type;
			const FValue Change = Value;
			if ((bMember && !ReadMember(Base, Member, Old)) || !MakeOperator(Symbol.Left(1), Old, Change, Value))
			{
				return false;
			}
		}
		const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
		Spec->SetStringField(TEXT("node_type"), TEXT("VariableSet"));
		Spec->SetStringField(TEXT("variable_name"), Member);
		if (bMember)
		{
			Spec->SetStringField(TEXT("member_parent"), Class->GetPathName());
		}
		const FString Node = AddNode(Spec);
		return (!bMember || Feed(Base, Node, TEXT("self"), nullptr)) && Feed(Value, Node, Member, Type) && AddExec(Node) && Finish();
	}

	// A node made elsewhere in the script joins the chain by its id
	if (Tokens.Num() == 1 && IsNodeRef(Tokens[0].Text))
	{
		return AddExec(Tokens[At++].Text) && Finish();
	}
	if (Bracket == INDEX_NONE)
	{
		return Fail(TEXT("expected a call, 'Variable = value', let, if, for, while, break or return"));
	}
	const int32 NodesBefore = Nodes.Num();
	FValue Value;
	if (!ParseOr(Value))
	{
		return false;
	}
	const FExecEnd* Last = Flow.IsEmpty() ? nullptr : &Flow.Last();
	if (Nodes.Num() == NodesBefore || !Last || Value.Kind != FValue::EKind::Pin || Last->Node != Value.Node)
	{
		return Fail(TEXT("this line does nothing, its value is not used"));
	}
	return Finish();
}

bool FClaireonScriptBlocks::If(int32 Indent)
{
	FValue Condition;
	if (!ParseOr(Condition) || !Expect(TEXT(":")))
	{
		return false;
	}
	const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
	Spec->SetStringField(TEXT("node_type"), TEXT("Branch"));
	const FString Branch = AddNode(Spec);
	if (!Feed(Condition, Branch, TEXT("Condition"), nullptr) || !AddExec(Branch))
	{
		return false;
	}
	++LineIndex;
	if (!Body(Indent))
	{
		return false;
	}
	const TArray<FExecEnd> ThenEnds = Flow;
	Flow = { { Branch, TEXT("else") } };
	if (LineIndex < Lines.Num() && Lines[LineIndex].Indent == Indent)
	{
		if (!LoadLine(LineIndex))
		{
			return false;
		}
		if (TakeWord(TEXT("elif")))
		{
			if (!If(Indent))
			{
				return false;
			}
		}
		else if (TakeWord(TEXT("else")))
		{
			++LineIndex;
			if (!Expect(TEXT(":")) || !Body(Indent))
			{
				return false;
			}
		}
	}
	Flow.Insert(ThenEnds, 0);
	return true;
}

bool FClaireonScriptBlocks::For()
{
	// for item in Items:   for item, index in Items:   for i in 0 to 5:
	const int32 Indent = Lines[LineIndex].Indent;
	if (AtEnd() || Tokens[At].Kind != EToken::Name)
	{
		return Fail(TEXT("expected 'for name in values:'"));
	}
	const FString Item = Tokens[At++].Text;
	FString Index;
	if (TakeSymbol(TEXT(",")) && !AtEnd())
	{
		Index = Tokens[At++].Text;
	}
	FValue First;
	if (!TakeWord(TEXT("in")))
	{
		return Fail(TEXT("expected 'for name in values:'"));
	}
	if (!ParseOr(First))
	{
		return false;
	}
	const bool bRange = TakeWord(TEXT("to"));
	FValue Last;
	if ((bRange && !ParseOr(Last)) || !Expect(TEXT(":")))
	{
		return false;
	}

	bool bBreak = false;
	for (int32 Line = LineIndex + 1; Line < Lines.Num() && Lines[Line].Indent > Indent; ++Line)
	{
		bBreak = bBreak || Lines[Line].Text == TEXT("break");
	}
	const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
	Spec->SetStringField(TEXT("node_type"), FString(bRange ? TEXT("ForLoop") : TEXT("ForEachLoop")) + (bBreak ? TEXT("WithBreak") : TEXT("")));
	const FString Loop = AddNode(Spec);
	FValue ItemValue;
	ItemValue.Kind = FValue::EKind::Pin;
	ItemValue.Node = Loop;
	ItemValue.Pin = bRange ? TEXT("Index") : TEXT("Array Element");
	const bool bFed = bRange ? Feed(First, Loop, TEXT("FirstIndex"), nullptr) && Feed(Last, Loop, TEXT("LastIndex"), nullptr) : Feed(First, Loop, TEXT("Array"), nullptr);
	if (!bFed || !AddExec(Loop, TEXT("execute"), TEXT("LoopBody")))
	{
		return false;
	}
	if (const FArrayProperty* Array = CastField<FArrayProperty>(First.Type))
	{
		ItemValue.Type = Array->Inner;
		ItemValue.Class = ClassOf(Array->Inner);
	}
	const TMap<FString, FValue> OuterScope = Scope;
	Scope.Add(Item, ItemValue);
	if (!Index.IsEmpty())
	{
		FValue IndexValue = ItemValue;
		IndexValue.Pin = TEXT("Array Index");
		IndexValue.Type = nullptr;
		IndexValue.Class = nullptr;
		Scope.Add(Index, IndexValue);
	}
	LoopStack.Push(bBreak ? Loop : FString());
	++LineIndex;
	const bool bBody = Body(Indent);
	LoopStack.Pop();
	Scope = OuterScope;
	Flow = { { Loop, TEXT("Completed") } };
	return bBody;
}

bool FClaireonScriptBlocks::While()
{
	const int32 Indent = Lines[LineIndex].Indent;
	const TArray<FExecEnd> Before = Flow;
	FValue Condition;
	if (!ParseOr(Condition) || !Expect(TEXT(":")))
	{
		return false;
	}
	if (Before.Num() != Flow.Num() || (!Flow.IsEmpty() && Before[0].Node != Flow[0].Node))
	{
		return Fail(TEXT("the condition of while is read again on each pass, it can only use pure functions"));
	}
	const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
	Spec->SetStringField(TEXT("node_type"), TEXT("WhileLoop"));
	const FString Loop = AddNode(Spec);
	if (!Feed(Condition, Loop, TEXT("Condition"), nullptr) || !AddExec(Loop, TEXT("execute"), TEXT("LoopBody")))
	{
		return false;
	}
	LoopStack.Push(FString());
	++LineIndex;
	const bool bBody = Body(Indent);
	LoopStack.Pop();
	Flow = { { Loop, TEXT("Completed") } };
	return bBody;
}

bool FClaireonScriptBlocks::Return()
{
	// return, return value, return Name=value, Other=value
	if (!AtEnd())
	{
		TArray<TPair<FString, FValue>> Values;
		do
		{
			TPair<FString, FValue>& Pair = Values.AddDefaulted_GetRef();
			Pair.Key = FString::Printf(TEXT("#%d"), Values.Num() - 1);
			if (At + 1 < Tokens.Num() && Tokens[At + 1].Text == TEXT("="))
			{
				Pair.Key = Tokens[At].Text;
				At += 2;
			}
			if (!ParseOr(Pair.Value))
			{
				return false;
			}
		}
		while (TakeSymbol(TEXT(",")));
		if (!AtEnd())
		{
			return Fail(FString::Printf(TEXT("'%s' is not expected here"), *Tokens[At].Text));
		}

		// The function has one return node from the start, each further return adds its own
		FString Result = TEXT("@result");
		if (bResultUsed)
		{
			const TSharedRef<FJsonObject> Spec = MakeShared<FJsonObject>();
			Spec->SetStringField(TEXT("node_type"), TEXT("Generic"));
			Spec->SetStringField(TEXT("class_name"), TEXT("K2Node_FunctionResult"));
			Result = AddNode(Spec);
		}
		bResultUsed = true;
		for (const TPair<FString, FValue>& Pair : Values)
		{
			if (!Feed(Pair.Value, Result, Pair.Key, nullptr))
			{
				return false;
			}
		}
		if (!AddExec(Result))
		{
			return false;
		}
	}
	Flow.Reset();
	++LineIndex;
	return true;
}
